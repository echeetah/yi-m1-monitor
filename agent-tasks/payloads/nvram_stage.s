
.arm
.section .text
.global _start
_start:
    push    {r4, r5, r6, r7, lr}

    /* Source: Factory Calibration NVRAM context in DRAM */
    ldr     r4, =0xC09B0000
    /* Destination: Fast SRAM staging buffer after code */
    ldr     r5, =0x5F43A000
    /* Size: 64 KB (16384 words) */
    ldr     r6, =0x00004000

copy_loop:
    ldr     r0, [r4], #4
    str     r0, [r5], #4
    subs    r6, r6, #1
    bne     copy_loop

    /* Signal completion by setting signature word at 0x5F439FF0 */
    ldr     r7, =0x5F439FF0
    ldr     r0, =0xDEADBEEF
    str     r0, [r7]

    pop     {r4, r5, r6, r7, pc}

.ltorg
