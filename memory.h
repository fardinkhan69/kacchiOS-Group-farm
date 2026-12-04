/* memory.h - A small, fixed-block memory manager */
#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

#define STACK_COUNT 8
#define STACK_SIZE  (16 * 1024)
#define HEAP_BLOCK_COUNT 32
#define HEAP_BLOCK_SIZE  1024
#define HEAP_TOTAL_SIZE (HEAP_BLOCK_COUNT * HEAP_BLOCK_SIZE)

/* Call once at boot, before making any allocations. */
void memory_init(void);

/* Return the beginning of a block, or NULL if allocation fails.
 * A stack grows downward on x86, so its initial top is base + STACK_SIZE.
 * Heap requests may use 1..HEAP_TOTAL_SIZE bytes, rounded up to 1 KB units.
 * Best-fit chooses the smallest contiguous free gap large enough.
 * Allocated memory is not automatically cleared.
 */
void* stack_alloc(void);
void* heap_alloc(size_t bytes);

/* Pass the exact pointer returned by allocation.
 * Return 1 on success, or 0 for NULL, an invalid pointer, or an unused block.
 */
int stack_free(void* address);
int heap_free(void* address);

/* These counts are in blocks, not bytes. */
int memory_free_stacks(void);
int memory_free_heap_blocks(void);
size_t memory_largest_free_heap(void);

#endif
