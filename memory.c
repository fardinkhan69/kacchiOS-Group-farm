/* memory.c - Reserve blocks in arrays; track each block with a used flag.
 * Briefly disable interrupts while changing flags, so another process cannot
 * choose the same block halfway through an allocation. Restore on every exit.
 */
#include "memory.h"
#include "interrupts.h"

/* These arrays belong to the kernel, so the linker reserves their memory.
 * We do not need to guess which addresses beyond the kernel are safe.
 * Aligning the arrays to 16 bytes also aligns every block in them.
 */
static uint8_t stacks[STACK_COUNT][STACK_SIZE] __attribute__((aligned(16)));
static uint8_t heap[HEAP_TOTAL_SIZE] __attribute__((aligned(16)));

/* Stack flags: 0 free, 1 used.
 * Heap map: 0 free, positive = allocation length at its first block,
 * -1 = continuation. No linked list or pointers between free blocks needed.
 */
static int stack_used[STACK_COUNT];
static int heap_used[HEAP_BLOCK_COUNT];

void memory_init(void) {
    int i;

    for (i = 0; i < STACK_COUNT; i++) {
        stack_used[i] = 0;
    }
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        heap_used[i] = 0;
    }
}

void* stack_alloc(void) {
    uint32_t flags = interrupt_save();
    int i;

    for (i = 0; i < STACK_COUNT; i++) {
        if (stack_used[i] == 0) {
            stack_used[i] = 1;
            interrupt_restore(flags);
            return stacks[i];
        }
    }
    interrupt_restore(flags);
    return NULL; /* All stack blocks are in use. */
}

int stack_free(void* address) {
    uint32_t flags = interrupt_save();
    int i;

    for (i = 0; i < STACK_COUNT; i++) {
        if (address == stacks[i] && stack_used[i] == 1) {
            stack_used[i] = 0;
            interrupt_restore(flags);
            return 1;
        }
    }
    interrupt_restore(flags);
    return 0;
}

void* heap_alloc(size_t bytes) {
    uint32_t flags = interrupt_save();
    int i;
    int j;
    int start;
    int length;
    int best_start = -1;
    int best_length = HEAP_BLOCK_COUNT + 1;
    int needed;

    if (bytes == 0 || bytes > HEAP_TOTAL_SIZE) {
        interrupt_restore(flags);
        return NULL;
    }
    needed = (bytes + HEAP_BLOCK_SIZE - 1) / HEAP_BLOCK_SIZE;
    i = 0;
    while (i < HEAP_BLOCK_COUNT) {
        if (heap_used[i] != 0) {
            i++;
            continue;
        }
        start = i;
        while (i < HEAP_BLOCK_COUNT && heap_used[i] == 0) {
            i++;
        }
        length = i - start;
        if (length >= needed && length < best_length) {
            best_start = start;
            best_length = length;
        }
    }
    if (best_start != -1) {
        heap_used[best_start] = needed;
        for (j = 1; j < needed; j++) {
            heap_used[best_start + j] = -1;
        }
        interrupt_restore(flags);
        return heap + best_start * HEAP_BLOCK_SIZE;
    }
    interrupt_restore(flags);
    return NULL;
}

int heap_free(void* address) {
    uint32_t flags = interrupt_save();
    int i;
    int j;
    int length;

    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        if (address == heap + i * HEAP_BLOCK_SIZE && heap_used[i] > 0) {
            length = heap_used[i];
            for (j = 0; j < length; j++) {
                heap_used[i + j] = 0;
            }
            interrupt_restore(flags);
            return 1;
        }
    }
    interrupt_restore(flags);
    return 0;
}

int memory_free_stacks(void) {
    uint32_t flags = interrupt_save();
    int i;
    int count = 0;

    for (i = 0; i < STACK_COUNT; i++) {
        if (stack_used[i] == 0) {
            count++;
        }
    }
    interrupt_restore(flags);
    return count;
}

int memory_free_heap_blocks(void) {
    uint32_t flags = interrupt_save();
    int i;
    int count = 0;

    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        if (heap_used[i] == 0) {
            count++;
        }
    }
    interrupt_restore(flags);
    return count;
}

size_t memory_largest_free_heap(void) {
    uint32_t flags = interrupt_save();
    int i;
    int run = 0;
    int largest = 0;
    for (i = 0; i < HEAP_BLOCK_COUNT; i++) {
        run = heap_used[i] == 0 ? run + 1 : 0;
        if (run > largest) {
            largest = run;
        }
    }
    interrupt_restore(flags);
    return largest * HEAP_BLOCK_SIZE;
}
