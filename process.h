/* process.h - Process records, private stacks, and lifecycle operations. */
#ifndef PROCESS_H
#define PROCESS_H

#include "memory.h"

#define PROCESS_LIMIT (STACK_COUNT + 1) /* Eight workers plus the null process. */
#define PROCESS_NAME_LENGTH 24
#define PROCESS_HEAP_LIMIT 4
#define MAILBOX_SIZE 4
#define PRIORITY_MAX 5
#define AGING_TICKS 5

typedef enum {
    CURRENT,
    READY,
    TERMINATED,
    SLEEPING,
    BLOCKED
} ProcessState;

typedef struct {
    int used; /* An unused table slot is different from a terminated process. */
    int pid;
    char name[PROCESS_NAME_LENGTH];
    ProcessState state;
    void (*entry)(void);
    void* stack_base;
    uint32_t* saved_stack; /* Registers and return address live on this stack. */
    void* heap_blocks[PROCESS_HEAP_LIMIT];
    uint32_t wake_tick; /* Absolute deadline for inspection while sleeping. */
    int priority;
    uint32_t wait_ticks;
    uint32_t messages[MAILBOX_SIZE];
    int message_head;
    int message_count;
} Process;

/* Call once at boot, after memory_init(). PID 0 is the null process. */
void process_init(void);

/* Create a READY process. Return its positive PID, or -1 on failure.
 * Names are copied and truncated to fit. Entry must not be NULL.
 */
int process_create(const char* name, void (*entry)(void));

/* Run only this worker until it exits, resuming it after each yield.
 * Kept for the step-2 demo. Use scheduler_run() to share turns among workers.
 * Both functions now execute workers on their own stacks.
 */
int process_run(int pid);

/* Scheduler operation: run a READY worker until yield, timer preemption, or exit.
 * Only null/console may call resume; returns 0 for an invalid request.
 */
int process_resume(int pid);

/* Scheduler queries. Hold interrupts disabled through selection and resume. */
int process_next_ready(int use_aging); /* Returns the next PID or -1. */
int process_has_sleepers(void);
int process_has_blocked_workers(void);

/* Yield pauses a worker; execution resumes after the call on its next turn.
 * Exit finishes a worker and never returns to it. Both are no-ops for null.
 */
void process_yield(void);
void process_exit(void);

/* Sleep for timer ticks (0 yields). Receive waits for a message if empty.
 * Send is nonblocking: returns 0 for a full mailbox or invalid destination.
 */
int process_sleep(uint32_t ticks);
int process_send(int destination_pid, uint32_t message);
int process_receive(uint32_t* message);
int process_set_priority(int pid, int priority);
int process_effective_priority(const Process* p);
void process_tick(uint32_t now); /* Timer handler: wake sleepers and age READY workers. */

/* Terminate a READY, SLEEPING, or BLOCKED process. CURRENT, null, and terminated processes are
 * rejected. A running entry function can return or call process_exit().
 */
int process_terminate(int pid);

/* Allocate/free heap blocks owned by a live worker process.
 * Use these wrappers for process memory so termination can reclaim it.
 */
void* process_heap_alloc(int pid, size_t bytes);
int process_heap_free(int pid, void* address);

int process_current_pid(void);
int process_heap_count(int pid);
const Process* process_get(int pid);
const Process* process_get_slot(int slot);
const char* process_state_name(ProcessState state);
void process_list(void);

/* Terminated records remain visible until their slots are reused.
 * Look up by PID again after creation; do not keep a pointer to a reused slot.
 * To inspect another process consistently with preemption active, surround
 * lookup and inspection with interrupt_save()/interrupt_restore().
 * PIDs are not reused during a boot session.
 */
#endif
