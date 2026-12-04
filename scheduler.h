#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "types.h"

#define QUANTUM_MAX_TICKS 100

typedef enum { ROUND_ROBIN, PRIORITY_AGING } SchedulerPolicy;
int scheduler_set_policy(SchedulerPolicy policy);
SchedulerPolicy scheduler_policy(void);

/* Called by null/console: run READY workers in ready-queue order by default.
 * Returns 1 when all workers finish. Returns 0 if called by a worker or if
 * only blocked receivers remain (console can send a message and run again).
 * With only sleepers left, idle until the timer wakes one.
 * Timer interrupts end a worker's turn when its time quantum expires.
 */
int scheduler_run(void);

/* Keep the step-3 lesson available: timer ticks continue, but no preemption. */
int scheduler_run_cooperative(void);

/* 1..100 ticks, about 10..1000 ms. Only null may change the quantum. */
int scheduler_set_quantum(uint32_t ticks);
uint32_t scheduler_quantum(void);
uint32_t scheduler_preemptions(void);

/* Internal hooks: dispatch reloads the slice; IRQ0 counts down to preemption. */
void scheduler_begin_turn(void);
void scheduler_tick(void);

#endif
