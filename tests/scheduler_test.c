#include "scheduler_test.h"
#include "scheduler.h"
#include "process.h"
#include "serial.h"

extern int register_test(uint32_t seed);

static int failures;
static int rounds;
static int pids[STACK_COUNT];
static int trace[9];
static int trace_count;
static int completed;
static int workers_ok;
static int exited_pid;
static void* exited_stack;
static int after_exit;
static int child_ran;
static int victim_pid;
static int victim_resumed;

static void check(int condition, const char* description) {
    serial_puts(condition ? "PASS: " : "FAIL: ");
    serial_puts(description);
    serial_puts("\n");
    if (!condition) {
        failures++;
    }
}

static int pools_are_free(void) {
    return memory_free_stacks() == STACK_COUNT &&
           memory_free_heap_blocks() == HEAP_BLOCK_COUNT;
}

static void counting_worker(void) {
    int pid = process_current_pid();
    const Process* self = process_get(pid);
    volatile int local_counter = pid * 100;
    uint8_t* data = process_heap_alloc(pid, 100);
    uint32_t address = (uint32_t)&local_counter;
    uint32_t base = (uint32_t)self->stack_base;
    uint32_t flags;
    int label = 0;
    int turn;
    int slot;
    int current_count;
    const Process* p;

    while (label < STACK_COUNT && pids[label] != pid) {
        label++;
    }
    if (address < base || address + sizeof(local_counter) > base + STACK_SIZE ||
        data == NULL || label == STACK_COUNT || scheduler_run_cooperative() != 0) {
        workers_ok = 0;
    }
    if (data != NULL) {
        data[0] = (uint8_t)pid;
    }

    for (turn = 0; turn < rounds; turn++) {
        if (rounds == 3 && trace_count < 9) {
            trace[trace_count++] = label * 10 + turn;
        }
        local_counter++;
        /* The assembly helper yields after loading worker-specific values. */
        if (!register_test((uint32_t)(pid * 1000 + turn))) {
            workers_ok = 0;
        }
        __asm__ volatile ("pushfl; popl %0" : "=r"(flags));
        current_count = 0;
        for (slot = 0; slot < PROCESS_LIMIT; slot++) {
            p = process_get_slot(slot);
            if (p != NULL && p->state == CURRENT) {
                current_count++;
            }
        }
        if (local_counter != pid * 100 + turn + 1 ||
            data == NULL || data[0] != (uint8_t)pid ||
            self->state != CURRENT || process_current_pid() != pid ||
            current_count != 1 || (flags & 0x600) != 0x200) {
            workers_ok = 0; /* IF is enabled; DF stays clear in ordinary C code. */
        }
    }
    completed++;
    /* Leave heap data allocated to exercise cleanup after real stack use. */
}

static void child_worker(void) {
    child_ran++;
}

static void exiting_worker(void) {
    check(process_heap_alloc(process_current_pid(), 100) != NULL,
          "an exiting worker owns heap memory before exit");
    process_exit();
    after_exit++; /* Must never execute. */
}

static void after_exit_worker(void) {
    const Process* old = process_get(exited_pid);
    int child;
    check(old != NULL && old->state == TERMINATED && old->stack_base == NULL &&
          process_heap_count(exited_pid) == 0 &&
          memory_free_stacks() == STACK_COUNT - 1 &&
          memory_free_heap_blocks() == HEAP_BLOCK_COUNT,
          "exit cleanup finishes on the boot stack before the next worker runs");
    child = process_create("reused-stack", child_worker);
    check(child > 0 && process_get(child)->stack_base == exited_stack,
          "the next worker can safely reuse the exited worker's stack");
}

static void paused_worker(void) {
    process_yield();
    victim_resumed++;
}

static void cancelling_worker(void) {
    check(process_get(victim_pid)->state == READY &&
          process_terminate(victim_pid) == 1,
          "a yielded READY worker can be terminated from another stack");
    check(process_create("replacement", child_worker) > 0,
          "a cancelled worker's slot can immediately hold a new process");
}

static void ready_order_worker(void) {
    trace[trace_count++] = process_current_pid();
}

static int targeted_entered;

static void targeted_worker(void) {
    targeted_entered++;
    process_yield();
    ready_order_worker();
}

static void check_ready_order(void) {
    int first = process_create("first", ready_order_worker);
    int removed = process_create("remove", ready_order_worker);
    int targeted = process_create("targeted", targeted_worker);
    int trailing = process_create("trailing", ready_order_worker);
    int replacement;
    int started;
    int removed_ok;
    SchedulerPolicy old_policy = scheduler_policy();

    scheduler_set_policy(ROUND_ROBIN);
    removed_ok = process_terminate(removed);
    replacement = process_create("replacement", ready_order_worker);
    trace_count = 0;
    targeted_entered = 0;
    started = process_resume(targeted);
    check(started && targeted_entered == 1 && trace_count == 0,
          "targeted resume runs the chosen worker before queued peers");
    scheduler_run_cooperative();
    check(removed_ok && trace_count == 4 && trace[0] == first && trace[1] == trailing &&
          trace[2] == replacement && trace[3] == targeted && pools_are_free(),
          "round-robin preserves ready order across slot reuse and targeted yield");
    scheduler_set_policy(old_policy);
}

static void ordered_receiver(void) {
    uint32_t message;
    if (process_receive(&message) && message == 42) {
        ready_order_worker();
    }
}

static void check_mailbox_ready_order(SchedulerPolicy policy) {
    int first = process_create("first-receiver", ordered_receiver);
    int second = process_create("second-receiver", ordered_receiver);
    int admitted;
    SchedulerPolicy old_policy = scheduler_policy();

    scheduler_set_policy(policy);
    trace_count = 0;
    admitted = process_resume(first) && process_resume(second) && trace_count == 0;
    admitted = process_send(second, 42) && admitted;
    admitted = process_send(first, 42) && admitted;
    scheduler_run_cooperative();
    check(admitted && trace_count == 2 && trace[0] == second && trace[1] == first &&
          pools_are_free(),
          policy == ROUND_ROBIN ? "blocked receivers become ready FIFO in send order" :
                                 "equal-priority receivers are dispatched in ready FIFO order");
    process_terminate(first);
    process_terminate(second);
    scheduler_set_policy(old_policy);
}

void scheduler_test(void) {
    int i;
    int expected[9] = {0, 10, 20, 1, 11, 21, 2, 12, 22};
    int valid;
    int follower;

    if (process_current_pid() != 0 || !pools_are_free()) {
        serial_puts("Scheduler test skipped: all worker memory must be free.\n");
        return;
    }
    failures = 0;
    serial_puts("\nScheduler tests\n");
    process_yield();
    process_exit(); /* Null cannot be exited. */
    check(scheduler_run_cooperative() == 1 && process_current_pid() == 0 &&
          process_get(0)->state == CURRENT && pools_are_free(),
          "no ready workers leaves the null process running");
    check(process_resume(-1) == 0 && process_resume(0) == 0 &&
          process_get_slot(-1) == NULL && process_get_slot(PROCESS_LIMIT) == NULL,
          "invalid resume and table lookups fail safely");

    rounds = 3;
    trace_count = 0;
    completed = 0;
    workers_ok = 1;
    for (i = 0; i < 3; i++) {
        pids[i] = process_create("counter", counting_worker);
    }
    scheduler_run_cooperative();
    valid = trace_count == 9;
    for (i = 0; i < 9; i++) {
        if (trace[i] != expected[i]) {
            valid = 0;
        }
    }
    check(valid && completed == 3,
          "round-robin order is A1 B1 C1 A2 B2 C2 A3 B3 C3");
    check(workers_ok,
          "private stack locals, heap data, registers, flags, and CURRENT survive yields");
    check(pools_are_free(), "returning from entries reclaims their real stacks and heap");

    rounds = 64;
    completed = 0;
    workers_ok = 1;
    for (i = 0; i < STACK_COUNT; i++) {
        pids[i] = process_create("stress", counting_worker);
    }
    scheduler_run_cooperative();
    check(completed == STACK_COUNT && workers_ok && pools_are_free(),
          "eight workers preserve their contexts across 512 yields");

    completed = 0;
    workers_ok = 1;
    pids[0] = process_create("alone", counting_worker);
    scheduler_run_cooperative();
    check(completed == 1 && workers_ok && pools_are_free(),
          "a sole worker can yield repeatedly and finish");

    after_exit = 0;
    child_ran = 0;
    exited_pid = process_create("exit-now", exiting_worker);
    follower = process_create("after-exit", after_exit_worker);
    if (exited_pid > 0 && follower > 0) {
        exited_stack = process_get(exited_pid)->stack_base;
        scheduler_run_cooperative();
        check(after_exit == 0 && child_ran == 1 && pools_are_free(),
              "explicit exit never returns and a worker created mid-run is scheduled");
    } else {
        check(0, "exit test workers can be created");
        process_terminate(exited_pid);
        process_terminate(follower);
    }

    victim_resumed = 0;
    child_ran = 0;
    victim_pid = process_create("pause-then-cancel", paused_worker);
    follower = process_create("cancel-other", cancelling_worker);
    if (victim_pid > 0 && follower > 0) {
        scheduler_run_cooperative();
        check(victim_resumed == 0 && child_ran == 1 && pools_are_free(),
              "cancelled contexts never resume and replacement contexts start fresh");
    } else {
        check(0, "cancellation test workers can be created");
        process_terminate(victim_pid);
        process_terminate(follower);
    }
    check_ready_order();
    check_mailbox_ready_order(ROUND_ROBIN);
    check_mailbox_ready_order(PRIORITY_AGING);
    check(process_current_pid() == 0 && process_get(0)->state == CURRENT,
          "the console regains CURRENT when scheduling finishes");
    serial_puts(failures == 0 ? "ALL SCHEDULER TESTS PASSED\n\n" :
                               "SCHEDULER TESTS FAILED\n\n");
}
