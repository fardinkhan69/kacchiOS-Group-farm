/* context_switch(&old_stack_pointer, new_stack_pointer)
 * Save this CPU context on its stack, then restore the other context.
 * This is 32-bit x86 code. Callers disable interrupts before changing state;
 * each resumed path restores its own interrupt state afterward.
 */
.section .text
.global context_switch
.type context_switch, @function
context_switch:
    pushfl                         /* Save flags (4 bytes). */
    pushal                         /* Save eight registers (32 bytes). */

    /* Our pushes moved the two C arguments 36 bytes farther away.
     * Offset 36 holds the return address; arguments are at 40 and 44.
     */
    movl 40(%esp), %eax
    movl %esp, (%eax)              /* Remember where this context stopped. */
    movl 44(%esp), %esp            /* Start using the other stack. */

    popal                         /* Restore registers from that stack. */
    popfl
    ret                           /* Resume its saved instruction address. */
.size context_switch, .-context_switch
.section .note.GNU-stack,"",@progbits
