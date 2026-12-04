/* Tests run inside the real kernel, using its actual memory pools. */
#include "memory_test.h"
#include "memory.h"
#include "serial.h"

static int failures;

static void check(int condition, const char* description) {
    if (condition) {
        serial_puts("PASS: ");
    } else {
        serial_puts("FAIL: ");
        failures++;
    }
    serial_puts(description);
    serial_puts("\n");
}

void memory_test(void) {
    uint8_t* stack_blocks[STACK_COUNT];
    uint8_t* heap_blocks[HEAP_BLOCK_COUNT];
    void* reused;
    int i;
    int j;
    int valid;
    int local_variable;

    /* Do not reset the allocator or disturb memory belonging to callers. */
    if (memory_free_stacks() != STACK_COUNT ||
        memory_free_heap_blocks() != HEAP_BLOCK_COUNT) {
        serial_puts("Memory test skipped: pools must be completely free.\n");
        return;
    }

    failures = 0;
    serial_puts("\nMemory manager tests\n");
    check(heap_alloc(0) == NULL &&
          heap_alloc(HEAP_TOTAL_SIZE + 1) == NULL &&
          heap_alloc((size_t)-1) == NULL,
          "zero and oversized heap requests are rejected");

    /* Fill every byte with a different value for each block. If blocks
     * overlap, later writes will damage the values in earlier blocks.
     */
    valid = 1;
    for (i = 0; i < STACK_COUNT; i++) {
        stack_blocks[i] = stack_alloc();
        if (stack_blocks[i] == NULL) {
            valid = 0;
        } else {
            if ((uint32_t)stack_blocks[i] % 16 != 0) {
                valid = 0;
            }
            for (j = 0; j < STACK_SIZE; j++) {
                stack_blocks[i][j] = (uint8_t)(i + 1);
            }
        }
    }
    check(valid, "all eight stacks allocate with 16-byte alignment");
    check(stack_alloc() == NULL && memory_free_stacks() == 0,
          "stack exhaustion returns NULL");

    valid = 1;
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        /* Include both smallest and largest supported requests. */
        heap_blocks[i] = heap_alloc(i == 0 ? 1 : HEAP_BLOCK_SIZE);
        if (heap_blocks[i] == NULL) {
            valid = 0;
        } else {
            if ((uint32_t)heap_blocks[i] % 16 != 0) {
                valid = 0;
            }
            for (j = 0; j < HEAP_BLOCK_SIZE; j++) {
                heap_blocks[i][j] = (uint8_t)(i + 50);
            }
        }
    }
    check(valid, "all thirty-two heap blocks allocate with 16-byte alignment");
    check(heap_alloc(1) == NULL && memory_free_heap_blocks() == 0,
          "heap exhaustion returns NULL");

    valid = 1;
    for (i = 0; i < STACK_COUNT; i++) {
        if (stack_blocks[i] == NULL) {
            valid = 0;
        } else {
            for (j = 0; j < STACK_SIZE; j++) {
                if (stack_blocks[i][j] != (uint8_t)(i + 1)) {
                    valid = 0;
                }
            }
        }
    }
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        if (heap_blocks[i] == NULL) {
            valid = 0;
        } else {
            for (j = 0; j < HEAP_BLOCK_SIZE; j++) {
                if (heap_blocks[i][j] != (uint8_t)(i + 50)) {
                    valid = 0;
                }
            }
        }
    }
    check(valid, "stack and heap contents survive without overlapping");

    check(stack_free(NULL) == 0 && heap_free(NULL) == 0 &&
          stack_free(&local_variable) == 0 &&
          heap_free(&local_variable) == 0 &&
          stack_free(heap_blocks[0]) == 0 &&
          heap_free(stack_blocks[0]) == 0,
          "NULL, unrelated, and wrong-pool pointers are rejected");

    if (stack_blocks[0] != NULL && heap_blocks[0] != NULL) {
        check(stack_free(stack_blocks[0] + 1) == 0 &&
              heap_free(heap_blocks[0] + 1) == 0,
              "pointers inside a block cannot free it");
        check(memory_free_stacks() == 0 && memory_free_heap_blocks() == 0,
              "invalid frees do not release allocated blocks");

        check(stack_free(stack_blocks[0]) == 1 &&
              stack_free(stack_blocks[0]) == 0,
              "a stack can be freed once, but not twice");
        reused = stack_alloc();
        check(reused == stack_blocks[0], "a freed stack is reused");
        stack_blocks[0] = reused;

        check(heap_free(heap_blocks[0]) == 1 &&
              heap_free(heap_blocks[0]) == 0,
              "a heap block can be freed once, but not twice");
        reused = heap_alloc(100);
        check(reused == heap_blocks[0], "a freed heap block is reused");
        heap_blocks[0] = reused;
    }

    valid = 1;
    for (i = 0; i < STACK_COUNT; i++) {
        if (stack_free(stack_blocks[i]) != 1) {
            valid = 0;
        }
    }
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        if (heap_free(heap_blocks[i]) != 1) {
            valid = 0;
        }
    }
    check(valid && memory_free_stacks() == STACK_COUNT &&
          memory_free_heap_blocks() == HEAP_BLOCK_COUNT,
          "freeing everything restores the original capacity");

    if (failures == 0) {
        serial_puts("ALL MEMORY TESTS PASSED\n\n");
    } else {
        serial_puts("MEMORY TESTS FAILED\n\n");
    }
}
