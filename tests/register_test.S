/* Set different callee-saved registers for each worker, yield, then check them.
 * int register_test(uint32_t seed);
 * This test is separate from the scheduler so its register checks are explicit.
 */
.section .text
.global register_test
.type register_test, @function
register_test:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    subl $12, %esp                 /* Keep the C call aligned to 16 bytes. */
    movl 32(%esp), %ebx            /* seed argument */
    leal 1(%ebx), %esi
    leal 2(%ebx), %edi
    leal 3(%ebx), %ebp
    call process_yield

    movl 32(%esp), %eax
    cmpl %eax, %ebx
    jne .failed
    incl %eax
    cmpl %eax, %esi
    jne .failed
    incl %eax
    cmpl %eax, %edi
    jne .failed
    incl %eax
    cmpl %eax, %ebp
    jne .failed
    movl $1, %eax
    jmp .done
.failed:
    xorl %eax, %eax
.done:
    addl $12, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
.size register_test, .-register_test
.section .note.GNU-stack,"",@progbits
