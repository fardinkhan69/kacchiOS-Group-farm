#include "bonus_test.h"
#include "demos.h"
#include "interrupts.h"
#include "io.h"
#include "process.h"
#include "scheduler.h"
#include "serial.h"

extern void timer_interrupt(void);

static int failures;
static int received_ok;
static int sleeping_pid;
static int cancelled;

static void check(int condition, const char* message) {
    serial_puts(condition ? "PASS: " : "FAIL: ");
    serial_puts(message);
    serial_puts("\n");
    if (!condition) failures++;
}

static int pools_free(void) {
    return memory_free_stacks() == STACK_COUNT &&
           memory_free_heap_blocks() == HEAP_BLOCK_COUNT;
}

static void receive_one(void) {
    uint32_t message;
    received_ok = process_receive(&message) && message == 99;
}

static void ring_receiver(void) {
    uint32_t message;
    int i;
    int pid = process_current_pid();
    received_ok = 1;
    for (i = 0; i < MAILBOX_SIZE; i++) {
        if (!process_receive(&message) || message != (uint32_t)i) received_ok = 0;
        if (!process_send(pid, i + MAILBOX_SIZE)) received_ok = 0;
    }
    for (i = MAILBOX_SIZE; i < 2 * MAILBOX_SIZE; i++) {
        if (!process_receive(&message) || message != (uint32_t)i) received_ok = 0;
    }
    if (process_receive(NULL) != 0 || process_sleep(0x80000000) != 0) received_ok = 0;
}

static void long_sleeper(void) {
    process_sleep(100);
    cancelled = -100; /* Must not be resumed after another worker cancels it. */
}

static void cancel_sleeper(void) {
    cancelled = process_get(sleeping_pid)->state == SLEEPING && process_terminate(sleeping_pid);
}

/* The last two workers are inserted two ticks after the first six. */
static const uint32_t sleep_delays[] = {3, 5, 7, 7, 9, 0x7fffffff, 5, 8};
enum { SLEEPERS = sizeof(sleep_delays) / sizeof(sleep_delays[0]) };
static int sleep_pids[SLEEPERS];
static int wake_trace[SLEEPERS];
static int wake_count;

static void queued_sleeper(void) {
    int pid = process_current_pid();
    int i;

    for (i = 0; i < SLEEPERS; i++) {
        if (sleep_pids[i] == pid) {
            if (process_sleep(sleep_delays[i])) {
                wake_trace[wake_count++] = pid;
            }
            return;
        }
    }
}

static int state_is(int pid, ProcessState state) {
    const Process* p = process_get(pid);
    return p != NULL && p->state == state;
}

static void check_sleep_order(void) {
    uint32_t flags = interrupt_save();
    uint8_t pic_mask = inb(0x21);
    const int insert_order[] = {5, 4, 2, 3, 1, 0};
    int valid = 1;
    int slot;
    int i;

    /* Workers enable IF when they start. Mask hardware IRQ0 so that only
     * the explicit timer interrupts below advance the sleep queue. */
    outb(0x21, pic_mask | 1);
    wake_count = 0;
    for (i = 0; i < 6; i++) {
        sleep_pids[i] = process_create("queued-sleeper", queued_sleeper);
    }
    for (i = 0; i < 6; i++) {
        slot = insert_order[i];
        if (!process_resume(sleep_pids[slot]) || !state_is(sleep_pids[slot], SLEEPING)) {
            valid = 0;
        }
    }
    timer_interrupt();
    timer_interrupt();
    valid = process_terminate(sleep_pids[1]) && valid; /* Remove the middle. */
    valid = process_terminate(sleep_pids[0]) && valid; /* Remove the head. */
    valid = process_terminate(sleep_pids[5]) && valid; /* Remove the tail. */
    sleep_pids[6] = process_create("replacement-sleeper", queued_sleeper);
    sleep_pids[7] = process_create("replacement-tail", queued_sleeper);
    valid = process_resume(sleep_pids[6]) && valid;
    valid = process_resume(sleep_pids[7]) && valid;
    check(valid && state_is(sleep_pids[6], SLEEPING) && state_is(sleep_pids[7], SLEEPING),
          "sleep queue supports head, middle, and tail cancellation followed by slot reuse");

    for (i = 2; i < 6; i++) timer_interrupt();
    check(state_is(sleep_pids[2], SLEEPING) && state_is(sleep_pids[3], SLEEPING) &&
          state_is(sleep_pids[4], SLEEPING) && state_is(sleep_pids[6], SLEEPING) &&
          state_is(sleep_pids[7], SLEEPING),
          "cancelling sleepers preserves the remaining deadlines through tick six");

    timer_interrupt();
    valid = state_is(sleep_pids[2], READY) && state_is(sleep_pids[3], READY) &&
            state_is(sleep_pids[4], SLEEPING) && state_is(sleep_pids[6], READY) &&
            state_is(sleep_pids[7], SLEEPING);
    timer_interrupt();
    valid = valid && state_is(sleep_pids[4], SLEEPING) && state_is(sleep_pids[7], SLEEPING);
    timer_interrupt();
    valid = valid && state_is(sleep_pids[4], READY) && state_is(sleep_pids[7], SLEEPING);
    timer_interrupt();
    check(valid && state_is(sleep_pids[7], READY),
          "tied sleepers wake at tick seven, followed by ticks nine and ten");

    /* A failed timing assertion must also leave the next suite usable. */
    for (i = 0; i < SLEEPERS; i++) {
        if (!state_is(sleep_pids[i], READY)) process_terminate(sleep_pids[i]);
    }
    outb(0x21, pic_mask);
    interrupt_restore(flags);
    scheduler_run_cooperative();
    check(wake_count == 5 && wake_trace[0] == sleep_pids[2] &&
          wake_trace[1] == sleep_pids[3] && wake_trace[2] == sleep_pids[6] &&
          wake_trace[3] == sleep_pids[4] && wake_trace[4] == sleep_pids[7] && pools_free(),
          "sleepers join the ready queue in deadline and insertion order");
}

static int zero_sleep_returned;

static void zero_sleeper(void) {
    zero_sleep_returned = process_sleep(0);
}

static void check_zero_sleep(void) {
    int pid = process_create("zero-sleeper", zero_sleeper);
    int yielded;

    zero_sleep_returned = 0;
    yielded = process_resume(pid) && state_is(pid, READY) && !zero_sleep_returned;
    scheduler_run_cooperative();
    check(yielded && zero_sleep_returned && pools_free(),
          "zero-tick sleep yields and returns successfully on the next turn");
}

static void brief_sleeper(void) {
    process_sleep(2);
}

static void check_process_run_interrupt_state(void) {
    int pid = process_create("direct-sleeper", brief_sleeper);
    uint32_t flags = interrupt_save();
    int completed = process_run(pid);
    uint32_t after = interrupt_save();
    interrupt_restore(flags);
    check(completed && (after & 0x200) == 0 && pools_free(),
          "process_run restores the caller's disabled interrupt flag after sleep");
}

void bonus_test(void) {
    int pid;
    int other;
    int i;
    uint8_t* allocation;
    void* left;
    void* right;
    void* combined;
    SchedulerPolicy old_policy = scheduler_policy();
    if (!pools_free() || process_current_pid() != 0) {
        serial_puts("Bonus tests skipped: all worker memory must be free.\n");
        return;
    }
    scheduler_set_policy(ROUND_ROBIN);
    failures = 0;
    serial_puts("\nBonus tests\n");
    allocation = heap_alloc(1500);
    if (allocation != NULL) {
        for (i = 0; i < 1500; i++) allocation[i] = (uint8_t)i;
    }
    check(allocation != NULL && memory_free_heap_blocks() == HEAP_BLOCK_COUNT - 2 &&
          allocation[1499] == (uint8_t)1499 && !heap_free(allocation + HEAP_BLOCK_SIZE),
          "multi-block allocations are contiguous and interior units cannot be freed");
    heap_free(allocation);
    check(heap_demo() && pools_free(), "best-fit preserves a large gap for a later large allocation");
    left = heap_alloc(2 * HEAP_BLOCK_SIZE);
    right = heap_alloc(3 * HEAP_BLOCK_SIZE);
    heap_free(left);
    heap_free(right);
    combined = heap_alloc(HEAP_TOTAL_SIZE);
    check(left != NULL && right != NULL && combined != NULL && memory_free_heap_blocks() == 0,
          "adjacent freed units combine into a reusable full-size heap");
    heap_free(combined);
    check(sleep_demo() && pools_free(), "sleepers wake on time even when the scheduler must idle");
    check(ipc_demo() && pools_free(), "send wakes a blocked receiver and delivers messages in order");

    received_ok = 0;
    pid = process_create("mailbox-ring", ring_receiver);
    for (i = 0; i < MAILBOX_SIZE; i++) process_send(pid, i);
    check(pid > 0 && !process_send(pid, 999), "a full mailbox rejects messages without overwriting data");
    scheduler_run();
    check(received_ok && pools_free(), "mailbox indices wrap and preserve FIFO order");
    check(!process_send(pid, 1) && !process_send(-1, 1) && !process_send(0, 1),
          "terminated, unknown, and null destinations reject messages");

    received_ok = 0;
    pid = process_create("wait-for-console", receive_one);
    check(pid > 0 && scheduler_run() == 0 && process_get(pid)->state == BLOCKED,
          "all-blocked scheduling returns control instead of spinning forever");
    check(process_send(pid, 99) && scheduler_run() == 1 && received_ok && pools_free(),
          "the console can send a message and resume blocked work");
    pid = process_create("cancel-blocked", receive_one);
    scheduler_run();
    check(process_terminate(pid) && pools_free(), "a blocked receiver can be terminated safely");

    cancelled = 0;
    sleeping_pid = process_create("cancel-sleeper", long_sleeper);
    other = process_create("canceller", cancel_sleeper);
    scheduler_run();
    check(sleeping_pid > 0 && other > 0 && cancelled == 1 && pools_free(),
          "a sleeping process can be cancelled before its wakeup");
    check_sleep_order();
    check_zero_sleep();
    check_process_run_interrupt_state();
    check(!process_sleep(1) && !process_set_priority(0, 1) &&
          !process_set_priority(-1, 1) && !scheduler_set_policy((SchedulerPolicy)99),
          "invalid sleep, priority, and policy requests are rejected");
    check(aging_demo() && pools_free(), "aging lets a low-priority worker run before a CPU-bound high-priority worker finishes");
    scheduler_set_policy(old_policy);
    check(pools_free() && process_current_pid() == 0, "bonus tests restore all memory and the console");
    serial_puts(failures == 0 ? "ALL BONUS TESTS PASSED\n\n" : "BONUS TESTS FAILED\n\n");
}
