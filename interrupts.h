#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include "types.h"

/* Save the old flags before disabling interrupts. Nested callers restore
 * their own old flags, so an inner function cannot enable interrupts early.
 */
static inline uint32_t interrupt_save(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void interrupt_restore(uint32_t flags) {
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

static inline void interrupt_enable(void) {
    __asm__ volatile ("sti" : : : "memory");
}

/* Install our GDT/IDT and remap the PIC. Leaves interrupts disabled. */
void interrupts_init(void);

#endif
