/* int preempt_register_test(volatile uint32_t* finished);
 * No C calls and no yield: only a timer interrupt can let another worker set
 * finished. MOV and JECXZ preserve flags while we wait, including CF and DF.
 */
.section .text
.global preempt_register_test
preempt_register_test:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp), %ebp
    movl $0x12345678, %eax
    movl $0x23456789, %ebx
    movl $0x3456789a, %edx
    movl $0x456789ab, %esi
    movl $0x56789abc, %edi
    stc
    std
1:
    movl (%ebp), %ecx
    jecxz 1b
    pushfl
    popl %ecx
    cld                           /* Return to C with the required clear DF. */
    andl $0x601, %ecx
    cmpl $0x601, %ecx             /* Carry, interrupt-enable, direction flags. */
    jne 2f
    cmpl $0x12345678, %eax
    jne 2f
    cmpl $0x23456789, %ebx
    jne 2f
    cmpl $0x3456789a, %edx
    jne 2f
    cmpl $0x456789ab, %esi
    jne 2f
    cmpl $0x56789abc, %edi
    jne 2f
    cmpl 20(%esp), %ebp
    jne 2f
    movl $1, %eax
    jmp 3f
2:
    xorl %eax, %eax
3:
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
.section .note.GNU-stack,"",@progbits
