/* scheduler.c - Round-robin, with optional timer-driven preemption. */
#include "scheduler.h"
#include "process.h"
#include "interrupts.h"

/* Both normal code and the interrupt handler access these values. */
static volatile uint32_t quantum = 5;
static volatile uint32_t slice_remaining;
static volatile uint32_t preemptions;
static volatile int timed_run;
static SchedulerPolicy policy = ROUND_ROBIN;

static int run_workers(int use_timer) {
    int next_pid;
    int blocked;
    uint32_t flags;

    if (process_current_pid() != 0) {
        return 0;
    }
    timed_run = use_timer;

    while (1) {
        flags = interrupt_save();
        next_pid = process_next_ready(policy == PRIORITY_AGING);
        if (next_pid == -1) {
            if (process_has_sleepers()) {
                /* CLI protected the queue check; STI+HLT makes wakeup atomic. */
                __asm__ volatile ("sti; hlt" : : : "memory");
                interrupt_restore(flags);
                continue;
            }
            blocked = process_has_blocked_workers();
            timed_run = 0;
            interrupt_restore(flags);
            return blocked ? 0 : 1;
        }
        process_resume(next_pid); /* Comes back when the worker yields/exits. */
        interrupt_restore(flags);
    }
}

int scheduler_set_policy(SchedulerPolicy requested) {
    if (process_current_pid() != 0 || (requested != ROUND_ROBIN && requested != PRIORITY_AGING)) {
        return 0;
    }
    policy = requested;
    return 1;
}

SchedulerPolicy scheduler_policy(void) {
    return policy;
}

int scheduler_run(void) {
    return run_workers(1);
}

int scheduler_run_cooperative(void) {
    return run_workers(0);
}

int scheduler_set_quantum(uint32_t ticks) {
    uint32_t flags = interrupt_save();
    if (process_current_pid() != 0 || ticks == 0 || ticks > QUANTUM_MAX_TICKS) {
        interrupt_restore(flags);
        return 0;
    }
    quantum = ticks;
    interrupt_restore(flags);
    return 1;
}

uint32_t scheduler_quantum(void) {
    return quantum;
}

uint32_t scheduler_preemptions(void) {
    return preemptions;
}

void scheduler_begin_turn(void) {
    /* Topic 14, p. 14: start every timed turn with a full quantum. */
    slice_remaining = quantum;
}

void scheduler_tick(void) {
    if (!timed_run || process_current_pid() == 0) {
        return;
    }
    if (--slice_remaining == 0) {
        preemptions++;
        process_yield(); /* Resumes inside this IRQ handler on the next turn. */
    }
}
