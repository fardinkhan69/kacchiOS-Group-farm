/* process.c - A process table is simply an array of process records. */
#include "process.h"
#include "interrupts.h"
#include "queue.h"
#include "scheduler.h"
#include "timer.h"
#include "serial.h"
#include "string.h"

enum { READY_HEAD = PROCESS_LIMIT, READY_TAIL, SLEEP_HEAD, SLEEP_TAIL };
static Process process_table[PROCESS_LIMIT];
/* Worker slots are also link indices. Slot 0 is never on a worker queue. */
static QueueLink worker_links[SLEEP_TAIL + 1];
/* Each sleeping slot holds ticks relative to its predecessor. */
static uint32_t sleep_delay[PROCESS_LIMIT];
static int current_pid;
static int next_pid;

extern void context_switch(uint32_t** old_stack, uint32_t* new_stack);

/* New workers start here; returning from their entry automatically exits. */
static void process_start(void) {
    const Process* p = process_get(process_current_pid());
    interrupt_enable(); /* State and stack are ready before the first IRQ. */
    p->entry();
    process_exit();
}

static uint32_t* prepare_stack(void* base) {
    uint32_t* sp = (uint32_t*)((uint8_t*)base + STACK_SIZE);
    int i;

    /* Pretend context_switch previously paused at process_start.
     * The extra return slot gives process_start the usual C stack alignment:
     * (ESP + 4) is divisible by 16 when a function begins.
     */
    *--sp = 0; /* Unused return address; process_start exits instead. */
    *--sp = (uint32_t)process_start;
    *--sp = 0x2; /* Initial flags: reserved bit set, interrupts disabled. */
    for (i = 0; i < 8; i++) {
        *--sp = 0; /* EAX, ECX, EDX, EBX, skipped ESP, EBP, ESI, EDI. */
    }
    return sp;
}

static Process* find_process(int pid) {
    int i;
    for (i = 0; i < PROCESS_LIMIT; i++) {
        if (process_table[i].used && process_table[i].pid == pid) {
            return &process_table[i];
        }
    }
    return NULL;
}

static void make_ready(Process* p) {
    p->state = READY;
    p->wait_ticks = 0;
    queue_insert_before(worker_links, p - process_table, READY_TAIL);
}

/* Topic 14, pp. 20-23: adapt Xinu's insertd() to use PIT ticks. */
static void sleep_insert(int slot, uint32_t ticks) {
    int successor = worker_links[SLEEP_HEAD].next;
    /* Pass existing equal deadlines to keep their original order. */
    while (successor != SLEEP_TAIL && ticks >= sleep_delay[successor]) {
        ticks -= sleep_delay[successor];
        successor = worker_links[successor].next;
    }
    sleep_delay[slot] = ticks;
    if (successor != SLEEP_TAIL) {
        sleep_delay[successor] -= ticks;
    }
    queue_insert_before(worker_links, slot, successor);
}

static void sleep_remove(int slot) {
    int successor = worker_links[slot].next;
    /* On cancellation, keep the next worker's deadline where it was. */
    if (successor != SLEEP_TAIL) {
        sleep_delay[successor] += sleep_delay[slot];
    }
    queue_remove(worker_links, slot);
}

int process_next_ready(int use_aging) {
    int slot = worker_links[READY_HEAD].next;
    int next_pid = -1;
    int best_priority = -1;

    if (!use_aging) {
        return slot == READY_TAIL ? -1 : process_table[slot].pid;
    }
    for (; slot != READY_TAIL; slot = worker_links[slot].next) {
        const Process* p = &process_table[slot];
        int priority = process_effective_priority(p);
        if (priority > best_priority) {
            next_pid = p->pid;
            best_priority = priority;
        }
    }
    return next_pid;
}

int process_has_sleepers(void) {
    return worker_links[SLEEP_HEAD].next != SLEEP_TAIL;
}

int process_has_blocked_workers(void) {
    int slot;
    for (slot = 1; slot < PROCESS_LIMIT; slot++) {
        if (process_table[slot].used && process_table[slot].state == BLOCKED) {
            return 1;
        }
    }
    return 0;
}

void process_init(void) {
    int i;
    for (i = 0; i < PROCESS_LIMIT; i++) {
        process_table[i].used = 0;
    }

    queue_init(worker_links, READY_HEAD, READY_TAIL);
    queue_init(worker_links, SLEEP_HEAD, SLEEP_TAIL);

    /* The console already runs on the boot stack. It needs no pool stack. */
    process_table[0].used = 1;
    process_table[0].pid = 0;
    strcpy(process_table[0].name, "null");
    process_table[0].state = CURRENT;
    current_pid = 0;
    next_pid = 1;
}

int process_create(const char* name, void (*entry)(void)) {
    uint32_t flags = interrupt_save();
    int i;
    int j;
    int created_pid;
    void* stack;
    Process* p;

    if (name == NULL || name[0] == '\0' || entry == NULL) {
        interrupt_restore(flags);
        return -1;
    }
    /* Stop before an int overflows rather than reusing an old PID. */
    if (next_pid == 0x7fffffff) {
        interrupt_restore(flags);
        return -1;
    }

    for (i = 1; i < PROCESS_LIMIT; i++) {
        p = &process_table[i];
        if (!p->used || (p->state == TERMINATED && p->stack_base == NULL)) {
            stack = stack_alloc();
            if (stack == NULL) {
                interrupt_restore(flags);
                return -1; /* Leave the old table record untouched. */
            }

            p->used = 1;
            p->pid = next_pid++;
            for (j = 0; j < PROCESS_NAME_LENGTH - 1 && name[j] != '\0'; j++) {
                p->name[j] = name[j];
            }
            p->name[j] = '\0';
            p->entry = entry;
            p->stack_base = stack;
            p->saved_stack = prepare_stack(stack);
            p->wake_tick = 0;
            p->priority = 0;
            p->message_head = 0;
            p->message_count = 0;
            for (j = 0; j < PROCESS_HEAP_LIMIT; j++) {
                p->heap_blocks[j] = NULL;
            }
            make_ready(p);
            created_pid = p->pid;
            interrupt_restore(flags);
            return created_pid;
        }
    }
    interrupt_restore(flags);
    return -1; /* No reusable process-table slot. */
}

/* Used only when the process is no longer executing. */
static void release_process(Process* p) {
    int i;
    for (i = 0; i < PROCESS_HEAP_LIMIT; i++) {
        if (p->heap_blocks[i] != NULL) {
            heap_free(p->heap_blocks[i]);
            p->heap_blocks[i] = NULL;
        }
    }
    stack_free(p->stack_base);
    p->stack_base = NULL;
    p->saved_stack = NULL;
    p->entry = NULL;
    p->state = TERMINATED;
    p->message_count = 0;
}

int process_resume(int pid) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(pid);
    if (current_pid != 0 || pid == 0 || p == NULL || p->state != READY) {
        interrupt_restore(flags);
        return 0;
    }

    queue_remove(worker_links, p - process_table);
    process_table[0].state = READY;
    p->state = CURRENT;
    p->wait_ticks = 0;
    current_pid = pid;
    scheduler_begin_turn();

    context_switch(&process_table[0].saved_stack, p->saved_stack);

    /* We are back on the boot stack. Only now may we free an exited stack. */
    current_pid = 0;
    process_table[0].state = CURRENT;
    if (p->state == TERMINATED) {
        release_process(p);
    }
    interrupt_restore(flags);
    return 1;
}

int process_run(int pid) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(pid);
    if (current_pid != 0 || pid == 0 || p == NULL || p->state != READY) {
        interrupt_restore(flags);
        return 0;
    }
    while (p->state != TERMINATED) {
        if (p->state == BLOCKED) {
            interrupt_restore(flags);
            return 0; /* The caller must arrange a message before continuing. */
        }
        if (p->state == SLEEPING) {
            /* Wait atomically for an IRQ, then recheck with IRQs disabled. */
            __asm__ volatile ("sti; hlt; cli" : : : "memory");
        } else {
            process_resume(pid);
        }
    }
    interrupt_restore(flags);
    return 1;
}

void process_yield(void) {
    uint32_t flags = interrupt_save();
    Process* p;
    if (current_pid == 0) {
        interrupt_restore(flags);
        return;
    }
    p = find_process(current_pid);
    make_ready(p);
    context_switch(&p->saved_stack, process_table[0].saved_stack);
    /* A timer handler saved IF=0; iret will restore the interrupted IF later.
     * A voluntary yield restores the caller's original interrupt state here.
     */
    interrupt_restore(flags);
}

void process_exit(void) {
    uint32_t flags = interrupt_save();
    Process* p;
    if (current_pid == 0) {
        interrupt_restore(flags);
        return;
    }
    p = find_process(current_pid);
    p->state = TERMINATED;
    /* Keep this stack allocated until process_resume regains the boot stack. */
    context_switch(&p->saved_stack, process_table[0].saved_stack);
    for (;;) { /* A terminated context must never be resumed. */
        __asm__ volatile ("hlt");
    }
}

int process_terminate(int pid) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(pid);
    if (pid == 0 || p == NULL || p->state == CURRENT || p->state == TERMINATED) {
        interrupt_restore(flags);
        return 0;
    }
    if (p->state == READY) {
        queue_remove(worker_links, p - process_table);
    } else if (p->state == SLEEPING) {
        sleep_remove(p - process_table);
    }
    release_process(p);
    interrupt_restore(flags);
    return 1;
}

void* process_heap_alloc(int pid, size_t bytes) {
    uint32_t flags = interrupt_save();
    int i;
    void* block;
    Process* p = find_process(pid);
    if (pid == 0 || p == NULL || p->state == TERMINATED) {
        interrupt_restore(flags);
        return NULL;
    }

    for (i = 0; i < PROCESS_HEAP_LIMIT; i++) {
        if (p->heap_blocks[i] == NULL) {
            block = heap_alloc(bytes);
            if (block == NULL) {
                interrupt_restore(flags);
                return NULL;
            }
            p->heap_blocks[i] = block;
            interrupt_restore(flags);
            return block;
        }
    }
    interrupt_restore(flags);
    return NULL;
}

int process_heap_free(int pid, void* address) {
    uint32_t flags = interrupt_save();
    int i;
    Process* p = find_process(pid);
    if (pid == 0 || p == NULL || p->state == TERMINATED || address == NULL) {
        interrupt_restore(flags);
        return 0;
    }

    for (i = 0; i < PROCESS_HEAP_LIMIT; i++) {
        if (p->heap_blocks[i] == address) {
            if (!heap_free(address)) {
                interrupt_restore(flags);
                return 0;
            }
            p->heap_blocks[i] = NULL;
            interrupt_restore(flags);
            return 1;
        }
    }
    interrupt_restore(flags);
    return 0;
}

int process_current_pid(void) {
    return current_pid;
}

int process_heap_count(int pid) {
    uint32_t flags = interrupt_save();
    int i;
    int count = 0;
    Process* p = find_process(pid);
    if (p == NULL) {
        interrupt_restore(flags);
        return -1;
    }
    for (i = 0; i < PROCESS_HEAP_LIMIT; i++) {
        if (p->heap_blocks[i] != NULL) {
            count++;
        }
    }
    interrupt_restore(flags);
    return count;
}

const Process* process_get(int pid) {
    return find_process(pid);
}

const Process* process_get_slot(int slot) {
    if (slot < 0 || slot >= PROCESS_LIMIT || !process_table[slot].used) {
        return NULL;
    }
    return &process_table[slot];
}

const char* process_state_name(ProcessState state) {
    switch (state) {
        case CURRENT: return "CURRENT";
        case READY: return "READY";
        case TERMINATED: return "TERMINATED";
        case SLEEPING: return "SLEEPING";
        case BLOCKED: return "BLOCKED";
        default: return "UNKNOWN";
    }
}

void process_list(void) {
    uint32_t flags = interrupt_save();
    int i;
    const Process* p;
    serial_puts("PID\tSTATE\t\tNAME\tHEAP ALLOCS\n");
    for (i = 0; i < PROCESS_LIMIT; i++) {
        p = &process_table[i];
        if (p->used) {
            serial_put_uint((uint32_t)p->pid);
            serial_puts("\t");
            serial_puts(process_state_name(p->state));
            serial_puts("\t");
            serial_puts(p->name);
            serial_puts("\t");
            serial_put_uint((uint32_t)process_heap_count(p->pid));
            serial_puts("\n");
        }
    }
    interrupt_restore(flags);
}

int process_sleep(uint32_t ticks) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(current_pid);
    if (current_pid == 0 || ticks > 0x7fffffff) {
        interrupt_restore(flags);
        return 0;
    }
    if (ticks == 0) {
        interrupt_restore(flags);
        process_yield();
        return 1;
    }
    p->wake_tick = timer_ticks() + ticks;
    p->state = SLEEPING;
    sleep_insert(p - process_table, ticks);
    context_switch(&p->saved_stack, process_table[0].saved_stack);
    interrupt_restore(flags);
    return 1;
}

int process_send(int destination_pid, uint32_t message) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(destination_pid);
    int tail;
    if (destination_pid == 0 || p == NULL || p->state == TERMINATED ||
        p->message_count == MAILBOX_SIZE) {
        interrupt_restore(flags);
        return 0;
    }
    tail = (p->message_head + p->message_count) % MAILBOX_SIZE;
    p->messages[tail] = message;
    p->message_count++;
    if (p->state == BLOCKED) {
        make_ready(p);
    }
    interrupt_restore(flags);
    return 1;
}

int process_receive(uint32_t* message) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(current_pid);
    if (current_pid == 0 || message == NULL) {
        interrupt_restore(flags);
        return 0;
    }
    while (p->message_count == 0) {
        p->state = BLOCKED;
        context_switch(&p->saved_stack, process_table[0].saved_stack);
    }
    *message = p->messages[p->message_head];
    p->message_head = (p->message_head + 1) % MAILBOX_SIZE;
    p->message_count--;
    interrupt_restore(flags);
    return 1;
}

int process_set_priority(int pid, int priority) {
    uint32_t flags = interrupt_save();
    Process* p = find_process(pid);
    if (current_pid != 0 || pid == 0 || p == NULL || p->state == TERMINATED ||
        priority < 0 || priority > PRIORITY_MAX) {
        interrupt_restore(flags);
        return 0;
    }
    p->priority = priority;
    interrupt_restore(flags);
    return 1;
}

int process_effective_priority(const Process* p) {
    int effective = p->priority + p->wait_ticks / AGING_TICKS;
    return effective > PRIORITY_MAX ? PRIORITY_MAX : effective;
}

void process_tick(uint32_t now) {
    int slot = worker_links[SLEEP_HEAD].next;
    (void)now; /* Sleep deltas advance once per IRQ regardless of tick wrap. */

    if (slot != SLEEP_TAIL) {
        sleep_delay[slot]--;
    }
    while (slot != SLEEP_TAIL && sleep_delay[slot] == 0) {
        sleep_remove(slot);
        make_ready(&process_table[slot]);
        slot = worker_links[SLEEP_HEAD].next;
    }

    for (slot = worker_links[READY_HEAD].next; slot != READY_TAIL;
         slot = worker_links[slot].next) {
        Process* p = &process_table[slot];
        if (p->wait_ticks < PRIORITY_MAX * AGING_TICKS) {
            p->wait_ticks++;
        }
    }
}
