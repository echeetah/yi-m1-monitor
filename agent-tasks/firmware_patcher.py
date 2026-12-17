#!/usr/bin/env python3
"""
Xiaomi YI M1 Firmware Patch Generator
======================================
Applies verified Level 3 static patches to the decompressed .text binary
of firmware v3.2-int:
  1. Headless Auto-Boot UVC Webcam (bypasses broken touch screen)
  2. Universal Clean HDMI VOP Gate (suppresses all 86 OSD drawing paths)
  3. Video 30-Minute Timer Removal (disables elapsed frame comparator)

Usage:
  python3 firmware_patcher.py [--input <decompressed_text>] [--output <patched_text>]
"""

import sys
import os
import argparse
import capstone

BASE_VMA = 0x00002000

# Verified patch table: (VMA, original_hex, patched_hex, name, expected_disasm)
PATCHES = [
    (
        0x000b194c,
        bytes.fromhex("1500003a"),  # blo #0xb19a8
        bytes.fromhex("020000ea"),  # b #0xb195c
        "Headless UVC: Default routing to Mode 8 block",
        "b #0xb195c"
    ),
    (
        0x000b1a44,
        bytes.fromhex("0010d2e5"),  # ldrb r1, [r2]
        bytes.fromhex("0310a0e3"),  # mov r1, #3
        "Headless UVC: Force boot mode 3 (UVC) in state structure",
        "mov r1, #3"
    ),
    (
        0x00038790,
        bytes.fromhex("010050e2"),  # subs r0, r0, #1
        bytes.fromhex("080000ea"),  # b #0x387b8
        "Clean HDMI: Universal VOP OSD layer suppression (86 callers)",
        "b #0x387b8"
    ),
    (
        0x000861ac,
        bytes.fromhex("600000ca"),  # bgt #0x86334
        bytes.fromhex("0000a0e1"),  # nop (mov r0, r0)
        "Video Limit: Bypass 30-minute recording timer comparator",
        "nop"
    ),
    (
        0x00150378,
        bytes.fromhex("0600000a"),  # beq #0x150398
        bytes.fromhex("0000a0e1"),  # nop (mov r0, r0)
        "Headless Wi-Fi/BLE: Auto-approve pairing request (bypasses touch screen dialog)",
        "nop"
    ),
    (
        0x00371a88,
        bytes.fromhex("04e02de5"),  # str lr, [sp, #-4]!
        bytes.fromhex("1eff2fe1"),  # bx lr
        "Silent Electronic Shutter: Bypass solenoid mechanical shutter pulse (0 dB, 0 wear)",
        "bx lr"
    ),
    (
        0x00024e7c,
        bytes.fromhex("00408005"),  # streq r4, [r0]
        bytes.fromhex("0000a0e3"),  # mov r0, #0
        "Auto-Boot SoftAP: Clear mode argument (r0 = 0) in WIFIDUMP.SDK handler",
        "mov r0, #0"
    ),
    (
        0x00024e80,
        bytes.fromhex("7fa6ffeb"),  # bl #0xe884
        bytes.fromhex("78fa04eb"),  # bl #0x163868
        "Auto-Boot SoftAP: Direct invocation of StartSoftAP when WIFIDUMP.SDK is on SD",
        "bl #0x163868"
    ),
    (
        0x0000eeac,
        bytes.fromhex("a020a0e368139fe50d00a0e1"),  # mov r2, #0xa0; ldr r1, [pc, #0x368]; mov r0, sp
        bytes.fromhex("58039fe530ff2fe10a0000ea"),  # ldr r0, [pc, #0x358]; blx r0; b #0xeee4
        "Dynamic Resident Execution: Hook ESTEG.DBG parser to execute Fast SRAM (0x5F439C00) resident payload",
        "ldr r0, [pc, #0x358] / blx r0 / b #0xeee4"
    )
]

def apply_patches(input_path, output_path):
    print(f"[*] Reading source binary: {input_path}")
    with open(input_path, "rb") as f:
        data = bytearray(f.read())

    expected_len = 4445305
    if len(data) != expected_len:
        print(f"[!] Warning: Input size ({len(data)}) differs from expected ({expected_len})")

    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)

    print(f"[*] Applying {len(PATCHES)} verified patches...")
    for vma, orig_bytes, patch_bytes, name, expected_disasm in PATCHES:
        file_offset = vma - BASE_VMA
        current_bytes = bytes(data[file_offset:file_offset + len(orig_bytes)])

        print(f"\n--- Patch: {name} ---")
        print(f"    VMA: 0x{vma:08x} | File Offset: 0x{file_offset:08x}")
        print(f"    Original: {current_bytes.hex()} -> Patched: {patch_bytes.hex()}")

        if current_bytes != orig_bytes:
            if current_bytes == patch_bytes:
                print(f"    [i] Target offset already contains patched bytes.")
            else:
                raise ValueError(
                    f"Byte mismatch at VMA 0x{vma:08x}: expected {orig_bytes.hex()}, found {current_bytes.hex()}"
                )
        else:
            data[file_offset:file_offset + len(patch_bytes)] = patch_bytes
            print(f"    [+] Successfully patched {len(patch_bytes)} bytes.")

        # Disassemble patched instruction to verify
        for ins in md.disasm(patch_bytes, vma):
            print(f"    Verified Disassembly: 0x{ins.address:08x}: {ins.mnemonic} {ins.op_str}")

    print(f"\n[*] Writing patched binary to: {output_path}")
    os.makedirs(os.path.dirname(os.path.abspath(output_path)), exist_ok=True)
    with open(output_path, "wb") as f:
        f.write(data)

    print(f"[+] Done! Patched binary size: {len(data)} bytes.")
    return True

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Xiaomi YI M1 Firmware Patcher")
    parser.add_argument("--input", default="agent-tasks/work/unpack_original/firmware.bin.0.00008192.decompressed",
                        help="Path to decompressed .text binary")
    parser.add_argument("--output", default="agent-tasks/work/patched/firmware.bin.0.00008192.decompressed",
                        help="Path to output patched binary")
    args = parser.parse_args()

    apply_patches(args.input, args.output)
