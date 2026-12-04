#include "process_test.h"
#include "process.h"
#include "serial.h"
#include "string.h"

static int failures;
static int expected_pid;
static int other_pid;
static int entry_calls;

static void check(int condition, const char* description) {
    serial_puts(condition ? "PASS: " : "FAIL: ");
    serial_puts(description);
    serial_puts("\n");
    if (!condition) {
        failures++;
    }
}

static void empty_entry(void) {
}

static void checked_entry(void) {
    const Process* p = process_get(process_current_pid());
    entry_calls++;
    check(p != NULL && p->pid == expected_pid && p->state == CURRENT &&
          process_get(0)->state == READY,
          "the running entry is CURRENT and null is READY");
    check(process_terminate(expected_pid) == 0,
          "a running process cannot free itself while still executing");
    check(process_run(other_pid) == 0 && process_get(other_pid)->state == READY,
          "nested execution is rejected without changing the other process");
    check(process_heap_alloc(expected_pid, 100) != NULL,
          "a running process can allocate owned heap memory");
    /* Deliberately leave the allocation for automatic exit cleanup. */
}

void process_test(void) {
    int pids[STACK_COUNT];
    void* held_stacks[STACK_COUNT];
    void* held_heap[HEAP_BLOCK_COUNT];
    void* blocks[PROCESS_HEAP_LIMIT];
    const Process* p;
    char name[] = "worker";
    int first;
    int second;
    int replacement;
    int i;
    int valid;

    if (process_current_pid() != 0 || memory_free_stacks() != STACK_COUNT ||
        memory_free_heap_blocks() != HEAP_BLOCK_COUNT) {
        serial_puts("Process test skipped: all worker memory must be free.\n");
        return;
    }
    failures = 0;
    serial_puts("\nProcess manager tests\n");
    p = process_get(0);
    check(p != NULL && p->state == CURRENT && p->stack_base == NULL &&
          process_terminate(0) == 0 && process_run(0) == 0,
          "null is CURRENT, uses the boot stack, and cannot be killed or run again");
    check(process_create(NULL, empty_entry) == -1 &&
          process_create("", empty_entry) == -1 &&
          process_create("bad", NULL) == -1 &&
          memory_free_stacks() == STACK_COUNT,
          "invalid creation requests leave memory unchanged");
    check(process_get(-1) == NULL && process_run(-1) == 0 &&
          process_terminate(-1) == 0 && process_heap_count(-1) == -1 &&
          process_heap_alloc(-1, 10) == NULL && process_heap_alloc(0, 10) == NULL &&
          process_heap_free(-1, NULL) == 0,
          "invalid PIDs and null-process heap requests are rejected");

    /* Taking stacks directly leaves table slots free but exhausts memory. */
    for (i = 0; i < STACK_COUNT; i++) {
        held_stacks[i] = stack_alloc();
    }
    check(process_create("no-stack", empty_entry) == -1 &&
          memory_free_stacks() == 0,
          "creation fails safely when no stack is available");
    for (i = 0; i < STACK_COUNT; i++) {
        stack_free(held_stacks[i]);
    }

    valid = 1;
    for (i = 0; i < STACK_COUNT; i++) {
        pids[i] = process_create("capacity", empty_entry);
        p = process_get(pids[i]);
        if (pids[i] < 1 || p == NULL || p->state != READY || p->stack_base == NULL) {
            valid = 0;
        }
        if (i > 0 && pids[i] <= pids[i - 1]) {
            valid = 0;
        }
    }
    check(valid && memory_free_stacks() == 0,
          "eight READY processes receive stacks and distinct increasing PIDs");
    check(process_create("overflow", empty_entry) == -1,
          "a full table rejects an additional process");
    for (i = 0; i < STACK_COUNT; i++) {
        process_terminate(pids[i]);
    }
    check(memory_free_stacks() == STACK_COUNT,
          "terminating READY processes returns all stacks");

    first = process_create(name, checked_entry);
    second = process_create("another-worker-with-a-very-long-name", empty_entry);
    if (first < 1 || second < 1) {
        check(0, "two workers can be created after the table was full");
        process_terminate(first);
        process_terminate(second);
        serial_puts("PROCESS TESTS FAILED\n\n");
        return;
    }
    name[0] = 'X';
    check(strcmp(process_get(first)->name, "worker") == 0 &&
          strlen(process_get(second)->name) == PROCESS_NAME_LENGTH - 1,
          "names are copied and long names are safely truncated");
    check(process_get(pids[0]) == NULL && first > pids[STACK_COUNT - 1] &&
          process_terminate(pids[0]) == 0,
          "reusing a table slot does not reuse its old PID");

    check(process_heap_alloc(first, 0) == NULL &&
          process_heap_alloc(first, HEAP_TOTAL_SIZE + 1) == NULL &&
          process_heap_count(first) == 0,
          "invalid heap sizes do not create ownership records");
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        held_heap[i] = heap_alloc(1);
    }
    check(process_heap_alloc(first, 1) == NULL && process_heap_count(first) == 0,
          "heap exhaustion leaves the process ownership list unchanged");
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        heap_free(held_heap[i]);
    }

    valid = 1;
    for (i = 0; i < PROCESS_HEAP_LIMIT; i++) {
        blocks[i] = process_heap_alloc(first, 10);
        if (blocks[i] == NULL) {
            valid = 0;
        }
    }
    check(valid && process_heap_count(first) == PROCESS_HEAP_LIMIT &&
          process_heap_alloc(first, 1) == NULL,
          "a process owns up to four heap blocks");
    check(process_heap_free(second, blocks[0]) == 0 &&
          process_heap_free(first, NULL) == 0 &&
          process_heap_count(first) == PROCESS_HEAP_LIMIT,
          "freeing with the wrong owner or NULL is rejected");
    check(process_heap_free(first, blocks[0]) == 1 &&
          process_heap_free(first, blocks[0]) == 0 &&
          process_heap_count(first) == PROCESS_HEAP_LIMIT - 1,
          "manual freeing removes ownership and rejects a repeated free");
    blocks[0] = process_heap_alloc(first, 10);
    check(blocks[0] != NULL && process_heap_count(first) == PROCESS_HEAP_LIMIT,
          "a released ownership slot can be reused");

    check(process_terminate(first) == 1 &&
          process_get(first)->state == TERMINATED &&
          process_get(first)->stack_base == NULL &&
          process_heap_count(first) == 0 &&
          memory_free_heap_blocks() == HEAP_BLOCK_COUNT &&
          memory_free_stacks() == STACK_COUNT - 1,
          "termination releases owned heap blocks and the reserved stack");
    check(process_run(first) == 0 && process_terminate(first) == 0 &&
          process_heap_alloc(first, 10) == NULL &&
          process_heap_free(first, blocks[0]) == 0,
          "terminated processes cannot run, allocate, or free again");

    replacement = process_create("runner", checked_entry);
    if (replacement > 0) {
        expected_pid = replacement;
        other_pid = second;
        entry_calls = 0;
        check(process_run(replacement) == 1 && entry_calls == 1,
              "run calls the entry function exactly once");
        check(process_get(replacement)->state == TERMINATED &&
              process_heap_count(replacement) == 0 &&
              process_current_pid() == 0 && process_get(0)->state == CURRENT &&
              process_get(second)->state == READY &&
              memory_free_heap_blocks() == HEAP_BLOCK_COUNT &&
              memory_free_stacks() == STACK_COUNT - 1,
              "returning cleans up the worker and restores the null process");
    } else {
        check(0, "a terminated slot can hold the runner");
    }
    process_terminate(second);
    check(memory_free_stacks() == STACK_COUNT &&
          memory_free_heap_blocks() == HEAP_BLOCK_COUNT,
          "the complete lifecycle leaves no stack or heap allocations behind");
    serial_puts(failures == 0 ? "ALL PROCESS TESTS PASSED\n\n" :
                               "PROCESS TESTS FAILED\n\n");
}
