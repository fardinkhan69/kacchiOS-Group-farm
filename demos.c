/* Small examples for the bonus lesson and the recorded demonstration. */
#include "demos.h"
#include "process.h"
#include "scheduler.h"
#include "timer.h"
#include "serial.h"

int heap_demo(void) {
    void* large;
    void* separator;
    void* small;
    void* tail;
    void* picked;
    void* remaining;
    int ok;
    if (memory_free_heap_blocks() != HEAP_BLOCK_COUNT) {
        return 0;
    }
    large = heap_alloc(4 * HEAP_BLOCK_SIZE);
    separator = heap_alloc(HEAP_BLOCK_SIZE);
    small = heap_alloc(2 * HEAP_BLOCK_SIZE);
    tail = heap_alloc(25 * HEAP_BLOCK_SIZE);
    heap_free(large);
    heap_free(small);
    serial_puts("Free gaps: 4 KB, then 2 KB (separated by a used block).\n");
    picked = heap_alloc(2 * HEAP_BLOCK_SIZE);
    remaining = heap_alloc(4 * HEAP_BLOCK_SIZE);
    ok = large != NULL && small != NULL && separator != NULL && tail != NULL &&
         picked == small && remaining == large;
    serial_puts(ok ? "Best-fit used the 2 KB gap; the 4 KB request still succeeds.\n" :
                     "Heap optimization demonstration failed.\n");
    heap_free(picked);
    heap_free(remaining);
    heap_free(separator);
    heap_free(tail);
    return ok && memory_largest_free_heap() == HEAP_TOTAL_SIZE;
}

static int sleeper_pid;
static int sleeping_seen;
static uint32_t slept_ticks;

static void sleeper(void) {
    uint32_t start = timer_ticks();
    serial_puts("Sleeper: sleeping for 3 ticks.\n");
    process_sleep(3);
    slept_ticks = timer_ticks() - start;
    serial_puts("Sleeper: awake after ");
    serial_put_uint(slept_ticks);
    serial_puts(" ticks.\n");
}

static void sleep_observer(void) {
    sleeping_seen = process_get(sleeper_pid)->state == SLEEPING;
    serial_puts("Observer: the sleeping worker does not run; I can run.\n");
    process_list();
}

int sleep_demo(void) {
    int observer;
    sleeping_seen = 0;
    slept_ticks = 0;
    sleeper_pid = process_create("sleeper", sleeper);
    observer = process_create("observer", sleep_observer);
    if (sleeper_pid < 0 || observer < 0) {
        process_terminate(sleeper_pid);
        process_terminate(observer);
        return 0;
    }
    scheduler_run();
    return sleeping_seen && slept_ticks >= 3;
}

static int receiver_pid;
static int blocked_seen;
static int messages_ok;

static void receiver(void) {
    uint32_t first;
    uint32_t second;
    serial_puts("Receiver: waiting for a message.\n");
    process_receive(&first);
    process_receive(&second);
    messages_ok = first == 42 && second == 84;
    serial_puts("Receiver: got ");
    serial_put_uint(first);
    serial_puts(" then ");
    serial_put_uint(second);
    serial_puts(" (FIFO order).\n");
}

static void sender(void) {
    blocked_seen = process_get(receiver_pid)->state == BLOCKED;
    serial_puts("Sender: receiver is BLOCKED; sending 42 and 84.\n");
    process_send(receiver_pid, 42);
    process_send(receiver_pid, 84);
}

int ipc_demo(void) {
    int sender_pid;
    blocked_seen = 0;
    messages_ok = 0;
    receiver_pid = process_create("receiver", receiver);
    sender_pid = process_create("sender", sender);
    if (receiver_pid < 0 || sender_pid < 0) {
        process_terminate(receiver_pid);
        process_terminate(sender_pid);
        return 0;
    }
    scheduler_run();
    return blocked_seen && messages_ok;
}

static volatile int low_ran;
static int high_finished;
static int aging_ok;
static uint32_t aging_start;

static void low_priority_worker(void) {
    aging_ok = !high_finished;
    low_ran = 1;
    serial_puts("Low-priority worker got a turn after ");
    serial_put_uint(timer_ticks() - aging_start);
    serial_puts(" ticks while the high-priority worker was still unfinished.\n");
}

static void high_priority_worker(void) {
    while (!low_ran && timer_ticks() - aging_start < 100) {
        __asm__ volatile ("nop");
    }
    high_finished = 1;
}

int aging_demo(void) {
    SchedulerPolicy old_policy = scheduler_policy();
    uint32_t old_quantum = scheduler_quantum();
    int low;
    int high;
    low_ran = high_finished = aging_ok = 0;
    low = process_create("low-priority", low_priority_worker);
    high = process_create("high-priority", high_priority_worker);
    if (low < 0 || high < 0) {
        process_terminate(low);
        process_terminate(high);
        return 0;
    }
    process_set_priority(low, 0);
    process_set_priority(high, PRIORITY_MAX);
    scheduler_set_quantum(1);
    scheduler_set_policy(PRIORITY_AGING);
    serial_puts("Aging: priority 0 waits while priority 5 keeps using the CPU.\n");
    aging_start = timer_ticks();
    scheduler_run();
    scheduler_set_policy(old_policy);
    scheduler_set_quantum(old_quantum);
    return aging_ok && low_ran && high_finished;
}
