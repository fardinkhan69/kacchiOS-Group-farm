.section .rodata
.align 8
kernel_gdt:
    .quad 0x0000000000000000       /* Required null descriptor. */
    .quad 0x00cf9a000000ffff       /* 0x08: flat 32-bit kernel code. */
    .quad 0x00cf92000000ffff       /* 0x10: flat 32-bit kernel data/stack. */
gdt_pointer:
    .word 23
    .long kernel_gdt

.section .text
.global load_kernel_gdt
load_kernel_gdt:
    lgdt gdt_pointer
    ljmp $0x08, $reload_segments
reload_segments:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret

.global timer_interrupt_entry
timer_interrupt_entry:
    /* CPU has already saved EFLAGS, CS, and EIP and disabled interrupts.
     * Save all registers because this is NOT an ordinary function call.
     */
    pushal
    cld                           /* Interrupted code may have DF set. */
    movl %esp, %ebp               /* EBP survives the C call and any switch. */
    andl $-16, %esp               /* Interrupt may arrive at any stack alignment. */
    call timer_interrupt
    movl %ebp, %esp
    popal
    iret                          /* Restore original EIP, CS, and flags. */

.macro EXCEPTION number
.global exception_\number
exception_\number:
    pushl $\number
    jmp exception_common
.endm
.irp number,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    EXCEPTION \number
.endr

.global unhandled_interrupt
unhandled_interrupt:
    pushl $255
exception_common:
    cli
    cld
    popl %eax                     /* Our vector number, above any CPU error code. */
    andl $-16, %esp
    subl $12, %esp
    pushl %eax
    call interrupt_panic          /* Does not return. */

.section .rodata
.global exception_entries
exception_entries:
.irp number,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    .long exception_\number
.endr
.section .note.GNU-stack,"",@progbits
