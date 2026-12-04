#ifndef TIMER_H
#define TIMER_H

#include "types.h"

#define TIMER_HZ 100 /* Approximately one tick every 10 milliseconds. */

/* Call after interrupts_init(), then enable interrupts when boot setup is done. */
void timer_init(void);
uint32_t timer_ticks(void);

#endif
