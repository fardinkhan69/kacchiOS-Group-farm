/* kernel.c - Main kernel with null process */
#include "types.h"
#include "serial.h"
#include "string.h"
#include "memory.h"
#include "process.h"
#include "scheduler.h"
#include "interrupts.h"
#include "timer.h"
#include "tests/memory_test.h"
#include "tests/process_test.h"
#include "tests/scheduler_test.h"
#include "tests/timer_test.h"
#include "tests/bonus_test.h"
#include "demos.h"

#define MAX_INPUT 128

static void demo_worker(void) {
    int pid = process_current_pid();
    char* message = process_heap_alloc(pid, 100);

    if (message != NULL) {
        strcpy(message, "Hello from a process-owned heap block!\n");
        serial_puts(message);
    }
    process_list(); /* Shows this worker as CURRENT. */
    serial_puts("Entry returning: its stack and heap will now be released.\n");
}

static void process_demo(void) {
    int first = process_create("worker-A", demo_worker);
    int second = process_create("worker-B", demo_worker);

    if (first == -1 || second == -1) {
        process_terminate(first);
        process_terminate(second);
        serial_puts("Cannot create both demo workers.\n");
        return;
    }
    serial_puts("Demo: run each worker to completion on its own stack.\n");
    serial_puts("Both workers start READY:\n");
    process_list();
    process_run(first);
    process_run(second);
    serial_puts("Both workers have TERMINATED; null is CURRENT again:\n");
    process_list();
}

static void scheduled_worker(void) {
    int turn;
    for (turn = 1; turn <= 3; turn++) {
        serial_puts(process_get(process_current_pid())->name);
        serial_puts(" turn ");
        serial_put_uint((uint32_t)turn);
        serial_puts("\n");
        process_yield();
    }
}

static void scheduler_demo(void) {
    int a = process_create("A", scheduled_worker);
    int b = process_create("B", scheduled_worker);
    int c = process_create("C", scheduled_worker);
    if (a < 0 || b < 0 || c < 0) {
        process_terminate(a);
        process_terminate(b);
        process_terminate(c);
        serial_puts("Cannot create all scheduler demo workers.\n");
        return;
    }
    serial_puts("Round-robin: each worker yields after printing its turn.\n");
    scheduler_run_cooperative(); /* Preserve the exact A/B/C learning demo. */
    serial_puts("All workers finished; back to the console.\n");
}

static void print_quantum(void) {
    serial_puts("Time quantum: ");
    serial_put_uint(scheduler_quantum());
    serial_puts(" ticks (about ");
    serial_put_uint(scheduler_quantum() * 10);
    serial_puts(" ms)\n");
}

static int starts_with(const char* text, const char* prefix) {
    while (*prefix != '\0') {
        if (*text++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static void change_quantum(const char* text) {
    uint32_t ticks = 0;
    if (*text == '\0') {
        serial_puts("Use quantum followed by 1..100 ticks.\n");
        return;
    }
    while (*text != '\0') {
        if (*text < '0' || *text > '9') {
            serial_puts("Use quantum followed by 1..100 ticks.\n");
            return;
        }
        ticks = ticks * 10 + (*text++ - '0');
        if (ticks > QUANTUM_MAX_TICKS) {
            serial_puts("Use quantum followed by 1..100 ticks.\n");
            return;
        }
    }
    if (!scheduler_set_quantum(ticks)) {
        serial_puts("Use quantum followed by 1..100 ticks.\n");
        return;
    }
    print_quantum();
}

void kmain(void) {
    char input[MAX_INPUT];
    int pos = 0;
    
    /* Initialize hardware */
    serial_init();
    memory_init();
    process_init();
    interrupts_init();
    timer_init();
    interrupt_enable();
    
    /* Print welcome message */
    serial_puts("\n");
    serial_puts("========================================\n");
    serial_puts("    kacchiOS - Minimal Baremetal OS\n");
    serial_puts("========================================\n");
    serial_puts("Hello from kacchiOS!\n");
    serial_puts("Running null process...\n\n");
    serial_puts("Commands: memtest, proctest, procdemo, schedtest, scheddemo, ps\n");
    serial_puts("Timer commands: timertest, timedemo, quantum, quantum <1..100>\n");
    serial_puts("Bonus: bonustest, heapdemo, sleepdemo, ipcdemo, agingdemo\n");
    serial_puts("Policy: policy rr, policy aging (default: rr)\n");
    print_quantum();
    serial_puts("\n");
    
    /* Main loop - the "null process" */
    while (1) {
        serial_puts("kacchiOS> ");
        pos = 0;
        
        /* Read input line */
        while (1) {
            char c = serial_getc();
            
            /* Handle Enter key */
            if (c == '\r' || c == '\n') {
                input[pos] = '\0';
                serial_puts("\n");
                break;
            }
            /* Handle Backspace */
            else if ((c == '\b' || c == 0x7F) && pos > 0) {
                pos--;
                serial_puts("\b \b");  /* Erase character on screen */
            }
            /* Handle normal characters */
            else if (c >= 32 && c < 127 && pos < MAX_INPUT - 1) {
                input[pos++] = c;
                serial_putc(c);  /* Echo character */
            }
        }
        
        /* Run the memory lesson, or keep the starter's echo behavior. */
        if (strcmp(input, "memtest") == 0) {
            memory_test();
        } else if (strcmp(input, "proctest") == 0) {
            process_test();
        } else if (strcmp(input, "procdemo") == 0) {
            process_demo();
        } else if (strcmp(input, "schedtest") == 0) {
            scheduler_test();
        } else if (strcmp(input, "scheddemo") == 0) {
            scheduler_demo();
        } else if (strcmp(input, "timertest") == 0) {
            timer_test();
        } else if (strcmp(input, "timedemo") == 0) {
            timer_demo();
        } else if (strcmp(input, "bonustest") == 0) {
            bonus_test();
        } else if (strcmp(input, "heapdemo") == 0) {
            if (!heap_demo()) serial_puts("Demo failed.\n");
        } else if (strcmp(input, "sleepdemo") == 0) {
            if (!sleep_demo()) serial_puts("Demo failed.\n");
        } else if (strcmp(input, "ipcdemo") == 0) {
            if (!ipc_demo()) serial_puts("Demo failed.\n");
        } else if (strcmp(input, "agingdemo") == 0) {
            if (!aging_demo()) serial_puts("Demo failed.\n");
        } else if (strcmp(input, "policy rr") == 0) {
            scheduler_set_policy(ROUND_ROBIN);
            serial_puts("Policy: round-robin\n");
        } else if (strcmp(input, "policy aging") == 0) {
            scheduler_set_policy(PRIORITY_AGING);
            serial_puts("Policy: priority with aging\n");
        } else if (strcmp(input, "quantum") == 0) {
            print_quantum();
        } else if (starts_with(input, "quantum ")) {
            change_quantum(input + 8);
        } else if (strcmp(input, "ps") == 0) {
            process_list();
        } else if (pos > 0) {
            serial_puts("You typed: ");
            serial_puts(input);
            serial_puts("\n");
        }
    }
    
    /* Should never reach here */
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
