.section .text.boot
.syntax unified
.arm

.global _start
.extern kmain
.extern arm_irq_dispatch
.extern __bss_start
.extern __bss_end
.extern _irq_stack_top
.extern _svc_stack_top

_vectors:
    ldr pc, _reset_addr
    ldr pc, _hang_addr
    ldr pc, _hang_addr
    ldr pc, _hang_addr
    ldr pc, _hang_addr
    nop
    ldr pc, _irq_addr
    ldr pc, _hang_addr

_reset_addr: .word _start
_hang_addr:  .word hang_loop
_irq_addr:   .word irq_handler_asm
_pad_vec:    .word 0, 0, 0, 0, 0
_vectors_end:

_start:
    /* Copy exception vector table + literal pool to physical 0x00000000 */
    ldr r0, =_vectors
    mov r1, #0
    ldr r2, =_vectors_end
1:
    cmp r0, r2
    bge 2f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 1b
2:
    /* Setup banked IRQ stack */
    msr cpsr_c, #0xD2
    ldr sp, =_irq_stack_top

    /* Setup SVC stack with IRQ masked until kernel initializes VIC */
    msr cpsr_c, #0xD3
    ldr sp, =_svc_stack_top

    /* Clear .bss */
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
3:
    cmp r0, r1
    bge 4f
    str r2, [r0], #4
    b 3b
4:
    bl kmain

hang_loop:
    wfi
    b hang_loop

irq_handler_asm:
    sub lr, lr, #4
    stmfd sp!, {r0-r12, lr}
    bl arm_irq_dispatch
    ldmfd sp!, {r0-r12, pc}^
