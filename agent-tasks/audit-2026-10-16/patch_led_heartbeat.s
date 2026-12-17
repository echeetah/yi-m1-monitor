
.arm
.section .text
.global _start
_start:
    push    {r4, r5, r6, r7, lr}

    /* 1. Configure GPIO Direction: Set Bit 12 as Output */
    ldr     r4, =0x30008014      /* GPIO Direction Register */
    ldr     r0, [r4]
    orr     r0, r0, #(1 << 12)
    str     r0, [r4]

    /* 2. Base GPIO Data Register */
    ldr     r5, =0x30008000

    /* 3. Blink 5 times */
    mov     r6, #5               /* Loop count */

blink_loop:
    /* Turn LED ON (Bit 12 HIGH) */
    ldr     r0, [r5]
    orr     r0, r0, #(1 << 12)
    str     r0, [r5]

    /* Delay ~250ms */
    ldr     r7, =0x00080000
delay_on:
    subs    r7, r7, #1
    bne     delay_on

    /* Turn LED OFF (Bit 12 LOW) */
    ldr     r0, [r5]
    bic     r0, r0, #(1 << 12)
    str     r0, [r5]

    /* Delay ~250ms */
    ldr     r7, =0x00080000
delay_off:
    subs    r7, r7, #1
    bne     delay_off

    subs    r6, r6, #1
    bne     blink_loop

    /* Clean exit: return to bootloader hook epilogue */
    pop     {r4, r5, r6, r7, pc}

.ltorg
