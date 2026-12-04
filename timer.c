/* timer.c - Program the PC interval timer and count its IRQ0 interrupts. */
#include "timer.h"
#include "io.h"
#include "scheduler.h"
#include "process.h"

static volatile uint32_t ticks;

void timer_init(void) {
    uint16_t divisor = 1193182 / TIMER_HZ;
    outb(0x43, 0x34); /* Channel 0, low/high divisor bytes, rate-generator mode. */
    outb(0x40, divisor & 0xff);
    outb(0x40, divisor >> 8);
    outb(0x21, 0xfe); /* Unmask only IRQ0 on the master PIC. */
}

uint32_t timer_ticks(void) {
    return ticks; /* An aligned 32-bit read is atomic on our single x86 CPU. */
}

void timer_interrupt(void) {
    ticks++;
    process_tick(ticks);
    /* Acknowledge BEFORE switching: the next process must receive timer IRQs
     * even while this process's interrupt handler waits to be resumed.
     */
    outb(0x20, 0x20);
    scheduler_tick();
}
