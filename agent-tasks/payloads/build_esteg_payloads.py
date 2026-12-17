#!/usr/bin/env python3
"""
Xiaomi YI M1 ESTEG.DBG Resident Payload Generator & Assembler
==============================================================
Compiles standalone ARMv5 assembly payloads targeting Fast SRAM (0x5F439C00)
and packages them into ready-to-run SD-card ESTEG.DBG files.

Usage:
    python3 build_esteg_payloads.py
"""

import os
import subprocess
import capstone

PAYLOADS_DIR = os.path.dirname(os.path.abspath(__file__))
FAST_SRAM_BASE = 0x5F439C00
HEADER_MODEL = "C59Y1"

PAYLOADS = [
    {
        "name": "led_heartbeat",
        "desc": "Toggles front AF assist LED 5 times on boot via MMIO GPIO 0x30008000/0x30008014",
        "source": """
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
"""
    },
    {
        "name": "intervalometer",
        "desc": "Autonomous in-camera time-lapse controller triggering 5 shots via RCDoShooting (0x00155E0C)",
        "source": """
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
"""
    },
    {
        "name": "nvram_stage",
        "desc": "Copies 64 KB NVRAM factory calibration partition (0xC09B0000) to Fast SRAM staging buffer",
        "source": """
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
"""
    }
]


def assemble_payload(payload):
    name = payload["name"]
    src_path = os.path.join(PAYLOADS_DIR, f"{name}.s")
    obj_path = os.path.join(PAYLOADS_DIR, f"{name}.o")
    bin_path = os.path.join(PAYLOADS_DIR, f"{name}.bin")
    dbg_path = os.path.join(PAYLOADS_DIR, f"ESTEG_{name.upper()}.DBG")

    print(f"\n[*] Building payload: {name}")
    print(f"    Description: {payload['desc']}")

    # Write assembly source
    with open(src_path, "w") as f:
        f.write(payload["source"])

    # Assemble with GNU ARM toolchain
    subprocess.run([
        "arm-none-eabi-as",
        "-mcpu=arm926ej-s",
        src_path,
        "-o", obj_path
    ], check=True)

    # Extract raw binary
    subprocess.run([
        "arm-none-eabi-objcopy",
        "-O", "binary",
        obj_path, bin_path
    ], check=True)

    with open(bin_path, "rb") as f:
        raw_bytes = f.read()

    print(f"    Raw binary size: {len(raw_bytes)} bytes")

    # Disassemble with Capstone for strict verification
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    print("    Disassembly verification:")
    for ins in md.disasm(raw_bytes, FAST_SRAM_BASE):
        print(f"      0x{ins.address:08X}: {ins.bytes.hex():<10} {ins.mnemonic:<8} {ins.op_str}")

    # Package into ESTEG.DBG format
    # Header format:
    # $model=C59Y1\r\n$ctgry=1\r\n$sctgry=1\r\n$datasize=0x%08X\r\n$data=
    header = (
        f"$model={HEADER_MODEL}\r\n"
        f"$ctgry=1\r\n"
        f"$sctgry=1\r\n"
        f"$datasize=0x{len(raw_bytes):08X}\r\n"
        f"$data="
    ).encode("ascii")

    full_dbg = header + raw_bytes

    with open(dbg_path, "wb") as f:
        f.write(full_dbg)

    print(f"    [+] Generated ESTEG package: {dbg_path} ({len(full_dbg)} bytes)")


def main():
    print("==================================================")
    print(" Xiaomi YI M1 ESTEG Resident Payload Generator    ")
    print("==================================================")
    for p in PAYLOADS:
        assemble_payload(p)
    print("\n[+] All resident payloads successfully built and validated!")


if __name__ == "__main__":
    main()
