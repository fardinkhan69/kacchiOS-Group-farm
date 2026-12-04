#include "timer_test.h"
#include "timer.h"
#include "scheduler.h"
#include "process.h"
#include "interrupts.h"
#include "serial.h"

extern int preempt_register_test(volatile uint32_t* finished);

static int failures;
static int first_pid;
static volatile uint32_t started[2];
static volatile uint32_t progress[2];
static volatile uint32_t first_start;
static volatile uint32_t first_gap;
static volatile uint32_t release_probe;
static int probe_passed;
static int workers_ok;
static int finished_workers;
static int victim_pid;
static int cancelled;

static uint32_t cpu_flags(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0" : "=r"(flags));
    return flags;
}

static int pools_are_free(void) {
    return memory_free_stacks() == STACK_COUNT &&
           memory_free_heap_blocks() == HEAP_BLOCK_COUNT;
}

static void check(int condition, const char* description) {
    serial_puts(condition ? "PASS: " : "FAIL: ");
    serial_puts(description);
    serial_puts("\n");
    if (!condition) {
        failures++;
    }
}

static void busy_worker(void) {
    int index = process_current_pid() == first_pid ? 0 : 1;
    uint32_t start = timer_ticks();
    uint32_t duration = scheduler_quantum() * 4;
    if (index == 0) {
        first_start = start;
    } else {
        first_gap = start - first_start;
    }
    started[index] = 1;
    /* No yield, output, sleep, or allocation in this loop. */
    while (timer_ticks() - start < duration) {
        progress[index]++;
    }
    if (!started[1 - index] || scheduler_set_quantum(2) != 0) {
        workers_ok = 0;
    }
}

static int run_busy_pair(void) {
    int second;
    started[0] = started[1] = 0;
    progress[0] = progress[1] = 0;
    workers_ok = 1;
    first_pid = process_create("busy-A", busy_worker);
    second = process_create("busy-B", busy_worker);
    if (first_pid < 0 || second < 0) {
        process_terminate(first_pid);
        process_terminate(second);
        return 0;
    }
    scheduler_run();
    return workers_ok && progress[0] > 0 && progress[1] > 0 && pools_are_free();
}

void timer_demo(void) {
    uint32_t before = scheduler_preemptions();
    serial_puts("Two CPU-bound workers; neither calls process_yield().\n");
    if (!run_busy_pair()) {
        serial_puts("Timer demo failed or worker memory was already in use.\n");
        return;
    }
    serial_puts("busy-A iterations: ");
    serial_put_uint(progress[0]);
    serial_puts("\nbusy-B iterations: ");
    serial_put_uint(progress[1]);
    serial_puts("\nTimer preemptions: ");
    serial_put_uint(scheduler_preemptions() - before);
    serial_puts("\nBoth workers finished without yielding.\n");
}

static void probe_worker(void) {
    probe_passed = preempt_register_test(&release_probe);
}

static void release_worker(void) {
    release_probe = 1;
}

static void stress_worker(void) {
    int pid = process_current_pid();
    uint32_t start = timer_ticks();
    uint8_t* data;
    int i;
    while (timer_ticks() - start < 12) {
        data = process_heap_alloc(pid, HEAP_BLOCK_SIZE);
        if (data == NULL) {
            workers_ok = 0;
            break;
        }
        for (i = 0; i < HEAP_BLOCK_SIZE; i++) {
            data[i] = (uint8_t)pid;
        }
        for (i = 0; i < HEAP_BLOCK_SIZE; i++) {
            if (data[i] != (uint8_t)pid) {
                workers_ok = 0;
            }
        }
        if (!process_heap_free(pid, data)) {
            workers_ok = 0;
        }
    }
    finished_workers++;
}

static void endless_worker(void) {
    for (;;) {
        __asm__ volatile ("nop");
    }
}

static void cancelling_worker(void) {
    cancelled = process_terminate(victim_pid);
}

void timer_test(void) {
    uint32_t old_quantum;
    uint32_t start;
    uint32_t before;
    uint32_t flags;
    void* block;
    void* stacks[STACK_COUNT];
    int pid;
    int other;
    int i;

    if (process_current_pid() != 0 || !pools_are_free()) {
        serial_puts("Timer test skipped: all worker memory must be free.\n");
        return;
    }
    failures = 0;
    old_quantum = scheduler_quantum();
    serial_puts("\nTimer and preemption tests\n");
    check((cpu_flags() & 0x200) != 0, "interrupts remain enabled after earlier tests");
    /* Report a failure instead of hanging if another test left IF clear. */
    interrupt_enable();
    start = timer_ticks();
    while (timer_ticks() == start) {
        __asm__ volatile ("nop");
    }
    check(timer_ticks() != start, "hardware timer ticks while the console is running");
    check(!scheduler_set_quantum(0) && !scheduler_set_quantum(101) &&
          !scheduler_set_quantum((uint32_t)-1) && scheduler_quantum() == old_quantum,
          "invalid quantum values are rejected without changing the setting");
    check(scheduler_set_quantum(100) && scheduler_quantum() == 100,
          "the maximum supported quantum is accepted");

    for (i = 0; i < STACK_COUNT; i++) {
        stacks[i] = stack_alloc();
    }
    check(stack_alloc() == NULL && process_create("no-stack", release_worker) == -1 &&
          (cpu_flags() & 0x200) != 0,
          "out-of-memory returns preserve the caller's interrupt state");
    for (i = 0; i < STACK_COUNT; i++) {
        stack_free(stacks[i]);
    }
    flags = interrupt_save();
    block = heap_alloc(10);
    heap_free(block);
    pid = process_create("nested-lock", release_worker);
    process_terminate(pid);
    check(block != NULL && pid > 0 && (cpu_flags() & 0x200) == 0,
          "nested memory/process operations keep an outer critical section disabled");
    interrupt_restore(flags);
    check((cpu_flags() & 0x200) != 0, "leaving the outer critical section restores interrupts");

    scheduler_set_quantum(1);
    before = scheduler_preemptions();
    check(run_busy_pair() && scheduler_preemptions() > before && first_gap <= 2,
          "one-tick slices run both CPU-bound workers without any yields");
    scheduler_set_quantum(3);
    before = scheduler_preemptions();
    check(run_busy_pair() && scheduler_preemptions() > before && first_gap >= 2 && first_gap <= 4,
          "changing to three ticks delays the next worker's first turn");

    scheduler_set_quantum(1);
    release_probe = 0;
    probe_passed = 0;
    pid = process_create("register-probe", probe_worker);
    other = process_create("release-probe", release_worker);
    if (pid > 0 && other > 0) {
        scheduler_run();
        check(probe_passed && pools_are_free(),
              "interrupt return preserves CPU registers plus carry/direction/interrupt flags");
    } else {
        check(0, "register probe workers can be created");
        process_terminate(pid);
        process_terminate(other);
    }

    workers_ok = 1;
    finished_workers = 0;
    before = scheduler_preemptions();
    for (i = 0; i < STACK_COUNT; i++) {
        if (process_create("memory-stress", stress_worker) < 0) {
            workers_ok = 0;
        }
    }
    scheduler_run();
    check(workers_ok && finished_workers == STACK_COUNT &&
          scheduler_preemptions() > before && pools_are_free(),
          "eight preempted workers allocate, verify, free, and exit without leaks");

    cancelled = 0;
    victim_pid = process_create("never-yields", endless_worker);
    other = process_create("cancel-preempted", cancelling_worker);
    if (victim_pid > 0 && other > 0) {
        scheduler_run();
        check(cancelled && pools_are_free(),
              "a preempted endless worker can be cancelled with its pending IRQ frame");
    } else {
        check(0, "cancellation workers can be created");
        process_terminate(victim_pid);
        process_terminate(other);
    }
    scheduler_set_quantum(old_quantum);
    check(process_current_pid() == 0 && (cpu_flags() & 0x200) != 0 &&
          scheduler_quantum() == old_quantum && pools_are_free(),
          "tests restore the console, quantum, interrupts, and memory capacity");
    serial_puts(failures == 0 ? "ALL TIMER TESTS PASSED\n\n" : "TIMER TESTS FAILED\n\n");
}
