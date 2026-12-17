
.arm
.section .text
.global _start
_start:
    push    {r4, r5, r6, lr}
    sub     sp, sp, #0x10        /* 16 bytes stack buffer for message context */

    /* Set shot count: 5 shots */
    mov     r4, #5

shot_loop:
    /* Trigger capture via RCDoShooting message context */
    /* msg[0] = 0x22 (EVENT_DO_SHOOTING), msg[1] = 0xC1514B4C */
    mov     r0, #0x22
    ldr     r1, =0xC1514B4C
    str     r0, [sp, #0]
    str     r1, [sp, #4]

    /* Call RCDoShooting */
    ldr     r2, =0x00155E0C
    blx     r2

    /* Delay between shots: ~3 seconds */
    ldr     r5, =0x00600000
delay_interval:
    subs    r5, r5, #1
    bne     delay_interval

    subs    r4, r4, #1
    bne     shot_loop

    add     sp, sp, #0x10
    pop     {r4, r5, r6, pc}

.ltorg
