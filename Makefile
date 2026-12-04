# Makefile for kacchiOS
# Use the same x86 cross-compiler on macOS and Linux.
CC = i686-elf-gcc
LD = i686-elf-ld
AS = i686-elf-as

CFLAGS = -m32 -ffreestanding -O2 -Wall -Wextra -nostdinc \
         -fno-builtin -fno-stack-protector -MMD -MP -I. \
         -mno-sse -mno-sse2 -mno-mmx -msoft-float
ASFLAGS = --32
LDFLAGS = -m elf_i386 -z noexecstack

OBJS = boot.o context.o kernel.o serial.o string.o memory.o queue.o process.o scheduler.o \
       interrupts.o interrupt_entry.o timer.o demos.o \
       tests/memory_test.o tests/process_test.o tests/scheduler_test.o tests/register_test.o \
       tests/timer_test.o tests/preempt_register_test.o tests/bonus_test.o

-include $(OBJS:.o=.d)

.DEFAULT_GOAL := all

all: kernel.elf

kernel.elf: $(OBJS) link.ld
	$(LD) $(LDFLAGS) -T link.ld -o $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.S
	$(AS) $(ASFLAGS) $< -o $@

run: kernel.elf
	qemu-system-i386 -kernel kernel.elf -m 64M -serial stdio -display none

run-vga: kernel.elf
	qemu-system-i386 -kernel kernel.elf -m 64M -serial mon:stdio

debug: kernel.elf
	qemu-system-i386 -kernel kernel.elf -m 64M -serial stdio -display none -s -S &
	@echo "Waiting for GDB connection on port 1234..."
	@echo "In another terminal run: gdb -ex 'target remote localhost:1234' -ex 'symbol-file kernel.elf'"

test: kernel.elf
	python3 tests/run_tests.py

clean:
	rm -f $(OBJS) $(OBJS:.o=.d) kernel.elf

.PHONY: all run run-vga debug test clean
