/* interrupts.c - Tell the CPU where interrupt handlers are located. */
#include "interrupts.h"
#include "io.h"
#include "serial.h"

typedef struct {
    uint16_t address_low;
    uint16_t code_segment;
    uint8_t zero;
    uint8_t attributes;
    uint16_t address_high;
} __attribute__((packed)) InterruptGate;

typedef struct {
    uint16_t size_minus_one;
    uint32_t address;
} __attribute__((packed)) TablePointer;

static InterruptGate idt[256];
extern void load_kernel_gdt(void);
extern void timer_interrupt_entry(void);
extern void unhandled_interrupt(void);
extern void (*exception_entries[32])(void);

static void set_gate(int vector, void (*handler)(void)) {
    uint32_t address = (uint32_t)handler;
    idt[vector].address_low = address & 0xffff;
    idt[vector].code_segment = 0x08; /* Our GDT's code descriptor. */
    idt[vector].zero = 0;
    idt[vector].attributes = 0x8e; /* Present, kernel-only, 32-bit interrupt gate. */
    idt[vector].address_high = address >> 16;
}

static void pic_write(uint16_t port, uint8_t value) {
    outb(port, value);
    outb(0x80, 0); /* Small I/O delay between PIC initialization commands. */
}

void interrupts_init(void) {
    int i;
    TablePointer descriptor;
    interrupt_save();
    load_kernel_gdt();
    for (i = 0; i < 256; i++) {
        set_gate(i, unhandled_interrupt);
    }
    for (i = 0; i < 32; i++) {
        set_gate(i, exception_entries[i]);
    }
    set_gate(32, timer_interrupt_entry);
    descriptor.size_minus_one = sizeof(idt) - 1;
    descriptor.address = (uint32_t)idt;
    __asm__ volatile ("lidt %0" : : "m"(descriptor) : "memory");

    /* Move hardware IRQs away from CPU exception vectors 0..31.
     * Master IRQs use 32..39; slave IRQs use 40..47.
     */
    pic_write(0x20, 0x11);
    pic_write(0xa0, 0x11);
    pic_write(0x21, 32);
    pic_write(0xa1, 40);
    pic_write(0x21, 4); /* Slave connected to master's IRQ2. */
    pic_write(0xa1, 2);
    pic_write(0x21, 1); /* 8086 mode; explicit end-of-interrupt acknowledgments. */
    pic_write(0xa1, 1);
    pic_write(0x21, 0xff); /* Keep every IRQ masked until timer_init(). */
    pic_write(0xa1, 0xff);
}

/* Exception stubs never return, so error-code/no-error-code frames may share
 * this fatal path. No attempt is made to recover from a broken kernel process.
 */
void interrupt_panic(uint32_t vector) {
    serial_puts("\nKERNEL EXCEPTION/UNHANDLED INTERRUPT: ");
    serial_put_uint(vector);
    serial_puts("\nCPU halted.\n");
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}
