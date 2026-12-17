#!/usr/bin/env python3
"""Build the shared ARM32 ELF analysis carrier for REA 7.2+ and zword.

The YI M1 firmware is stored as raw decompressed sections (.text/.rodata/.data),
not as an executable format.  Both REA (Ghidra) and zword need an ELF container
and different extra evidence from it:

* zword requires a verified ARM32 A32 code mode.  A plain ELF is not enough;
  the ELF mapping symbol `$a` at the start of .text supplies that evidence.
* REA 7.2's Ghidra ARM lane accepts only ELF32/LE/ET_EXEC/EABI5 with
  EF_ARM_ABI_FLOAT_HARD and a complete .ARM.attributes section declaring
  Tag_CPU_arch=v7 and Tag_CPU_arch_profile='A'.

The carrier therefore advertises the armv7-A hard-float profile REA's bounded
lane requires.  That is an *analysis wrapper* declaration, not a claim that the
camera firmware was compiled as armhf.  Everything else in the carrier comes
from the trusted decompressed sections; no firmware byte is modified.

The output is a derived analysis artifact.  Keep it outside the repository (or
under a git-ignored path); never publish it with firmware-derived bytes.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import struct
import sys

TEXT_VMA = 0x2000
RODATA_VMA = 0x43F800
DATA_VMA = 0xC09B0000

EF_ARM_EABI5 = 0x05000000
EF_ARM_ABI_FLOAT_HARD = 0x00000400
SHT_ARM_ATTRIBUTES = 0x70000003

# ARM EABI build attributes used by the wrapper's .ARM.attributes.
TAG_CPU_NAME = 5
TAG_CPU_ARCH = 6
TAG_CPU_ARCH_PROFILE = 7
TAG_ARM_ISA_USE = 8
TAG_THUMB_ISA_USE = 9
TAG_FP_ARCH = 10
TAG_ABI_VFP_ARGS = 28


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def uleb128(value: int) -> bytes:
    if value < 0:
        raise ValueError("ULEB128 value must be non-negative")
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            out.append(byte | 0x80)
        else:
            out.append(byte)
            return bytes(out)


def attribute_tag(tag: int, value: int | bytes) -> bytes:
    """Encode one attribute tag; bytes values are null-terminated strings."""
    if isinstance(value, bytes):
        return uleb128(tag) + value + b"\0"
    return uleb128(tag) + uleb128(value)


def build_arm_attributes(cpu_name: bytes = b"7-A") -> bytes:
    """Build a complete, minimal `aeabi` .ARM.attributes section.

    Format (ARM EABI build attributes):
      'A' format version
      subsection: u32 length, "aeabi\\0", attribute blocks
      block: ULEB scope (1 = Tag_File), u32 length, tags
    """
    tags = b"".join([
        attribute_tag(TAG_CPU_NAME, cpu_name),
        attribute_tag(TAG_CPU_ARCH, 10),            # Tag_CPU_arch = v7
        attribute_tag(TAG_CPU_ARCH_PROFILE, ord("A")),  # Application profile
        attribute_tag(TAG_ARM_ISA_USE, 1),
        attribute_tag(TAG_THUMB_ISA_USE, 1),
        attribute_tag(TAG_FP_ARCH, 3),              # VFPv3
        attribute_tag(TAG_ABI_VFP_ARGS, 1),         # hard-float calling convention
    ])
    scope = uleb128(1)  # Tag_File
    block = scope + struct.pack("<I", len(scope) + 4 + len(tags)) + tags
    owner = b"aeabi\0"
    subsection = struct.pack("<I", 4 + len(owner) + len(block)) + owner + block
    return b"A" + subsection


def build_elf(
    text: bytes,
    rodata: bytes,
    data: bytes,
    *,
    include_attributes: bool = True,
    hard_float: bool = True,
) -> bytes:
    """Build the carrier and return its bytes.

    include_attributes/hard_float exist only to reproduce the legacy zword
    wrapper; the REA+zword pipeline uses the defaults.
    """
    off_text = 0x1000
    off_ro = align(off_text + len(text), 0x1000)
    off_data = align(off_ro + len(rodata), 0x1000)

    attrs = build_arm_attributes() if include_attributes else b""
    off_attr = align(off_data + len(data), 0x100) if include_attributes else 0

    strtab = b"\0$a\0"
    cursor = off_attr + len(attrs) if include_attributes else off_data + len(data)
    off_str = align(cursor, 0x100)
    off_sym = align(off_str + len(strtab), 4)
    # Null symbol followed by a local NOTYPE mapping symbol `$a` at .text.
    symtab = b"\0" * 16 + struct.pack(
        "<IIIBBH", 1, TEXT_VMA, 0, 0x00, 0, 1)

    off_shstr = align(off_sym + len(symtab), 0x100)
    section_names = [".text", ".rodata", ".data"]
    if include_attributes:
        section_names.append(".ARM.attributes")
    section_names += [".symtab", ".strtab", ".shstrtab"]
    shstr = b"\0"
    name_offsets = {}
    for name in section_names:
        name_offsets[name] = len(shstr)
        shstr += name.encode("ascii") + b"\0"

    section_count = 1 + len(section_names)  # null section + payload sections
    ehsize, phentsize, phnum = 52, 32, 3
    shentsize = 40
    phoff = ehsize
    shoff = align(phoff + phnum * phentsize, 16)

    ident = b"\x7fELF\x01\x01\x01\x00" + b"\0" * 8
    flags = EF_ARM_EABI5 | (EF_ARM_ABI_FLOAT_HARD if hard_float else 0)
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        ident,
        2,                       # ET_EXEC
        40,                      # EM_ARM
        1,                       # EV_CURRENT
        TEXT_VMA,                # e_entry
        phoff,
        shoff,
        flags,
        ehsize,
        phentsize,
        phnum,
        shentsize,
        section_count,
        len(section_names) - 1,  # e_shstrndx
    )
    phb = b"".join([
        struct.pack("<8I", 1, off_text, TEXT_VMA, TEXT_VMA,
                    len(text), len(text), 5, 0x1000),
        struct.pack("<8I", 1, off_ro, RODATA_VMA, RODATA_VMA,
                    len(rodata), len(rodata), 4, 0x1000),
        struct.pack("<8I", 1, off_data, DATA_VMA, DATA_VMA,
                    len(data), len(data), 6, 0x1000),
    ])

    def shdr(name, typ, shflags, addr, off, size, link=0, info=0,
             algn=4, entsize=0):
        return struct.pack("<10I", name, typ, shflags, addr, off, size,
                           link, info, algn, entsize)

    shdrs = [shdr(0, 0, 0, 0, 0, 0)]
    shdrs.append(shdr(name_offsets[".text"], 1, 6, TEXT_VMA,
                      off_text, len(text)))
    shdrs.append(shdr(name_offsets[".rodata"], 1, 2, RODATA_VMA,
                      off_ro, len(rodata)))
    shdrs.append(shdr(name_offsets[".data"], 1, 3, DATA_VMA,
                      off_data, len(data)))
    if include_attributes:
        shdrs.append(shdr(name_offsets[".ARM.attributes"],
                          SHT_ARM_ATTRIBUTES, 0, 0, off_attr, len(attrs),
                          algn=1))
    symtab_index = len(shdrs)
    strtab_index = symtab_index + 1
    shdrs.append(shdr(name_offsets[".symtab"], 2, 0, 0, off_sym,
                      len(symtab), link=strtab_index, info=2,
                      algn=4, entsize=16))
    shdrs.append(shdr(name_offsets[".strtab"], 3, 0, 0, off_str,
                      len(strtab), algn=1))
    shdrs.append(shdr(name_offsets[".shstrtab"], 3, 0, 0, off_shstr,
                      len(shstr), algn=1))
    assert len(shdrs) == section_count
    shb = b"".join(shdrs)

    # Section data sits after the header tables (which are placed near the
    # start of the file); size the buffer by the largest region end so slice
    # assignment writes at the intended offsets instead of appending.
    file_end = max(
        off_shstr + len(shstr),
        shoff + len(shb),
        off_text + len(text),
        off_ro + len(rodata),
        off_data + len(data),
        off_str + len(strtab),
        off_sym + len(symtab),
        off_attr + len(attrs) if include_attributes else 0,
    )
    buf = bytearray(align(file_end, 16))
    buf[0:len(ehdr)] = ehdr
    buf[phoff:phoff + len(phb)] = phb
    buf[shoff:shoff + len(shb)] = shb
    buf[off_text:off_text + len(text)] = text
    buf[off_ro:off_ro + len(rodata)] = rodata
    buf[off_data:off_data + len(data)] = data
    if include_attributes:
        buf[off_attr:off_attr + len(attrs)] = attrs
    buf[off_str:off_str + len(strtab)] = strtab
    buf[off_sym:off_sym + len(symtab)] = symtab
    buf[off_shstr:off_shstr + len(shstr)] = shstr
    return bytes(buf)


def validate_manifest(manifest: dict, blobs: dict[str, bytes]) -> list[str]:
    problems: list[str] = []
    expected = {s.get("name"): s for s in manifest.get("sections", [])}
    for name, vma in ((".text", TEXT_VMA), (".rodata", RODATA_VMA),
                      (".data", DATA_VMA)):
        rec = expected.get(name)
        if rec is None:
            problems.append(f"manifest: section {name} missing")
            continue
        if rec.get("vma") != vma:
            problems.append(
                f"manifest: {name} vma {rec.get('vma')!r} != {vma:#x}")
        if rec.get("output_length") != len(blobs[name]):
            problems.append(
                f"manifest: {name} length {rec.get('output_length')!r} "
                f"!= {len(blobs[name])}")
        got = hashlib.sha256(blobs[name]).hexdigest()
        if rec.get("output_sha256") != got:
            problems.append(f"manifest: {name} sha256 differs")
    return problems


def load_sections(root: pathlib.Path) -> tuple[dict[str, bytes], dict]:
    trusted = root / "derived" / "trusted"
    blobs = {
        name: (trusted / (name.lstrip(".") + ".decompressed")).read_bytes()
        for name in (".text", ".rodata", ".data")
    }
    manifest_path = trusted / "MANIFEST.json"
    manifest = json.loads(manifest_path.read_text()) if manifest_path.exists() else {}
    return blobs, manifest


def main() -> int:
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--open-firmware", default="open-firmware",
                    help="path to open-firmware/ (default: ./open-firmware)")
    ap.add_argument("--output", default="/tmp/m1-firmware-arm32-rea-zword.elf",
                    help="output carrier path (never inside open-firmware/)")
    ap.add_argument("--metadata", help="optional JSON metadata output path")
    ap.add_argument("--no-attributes", action="store_true",
                    help="omit .ARM.attributes (legacy zword-only carrier)")
    ap.add_argument("--no-hard-float", action="store_true",
                    help="omit EF_ARM_ABI_FLOAT_HARD (legacy zword-only)")
    args = ap.parse_args()

    root = pathlib.Path(args.open_firmware).expanduser().resolve()
    if not (root / "derived" / "trusted" / "text.decompressed").is_file():
        print(f"error: {root}/derived/trusted/text.decompressed not found. "
              "Pass --open-firmware with the path to the open-firmware repo.",
              file=sys.stderr)
        return 2
    blobs, manifest = load_sections(root)
    problems = validate_manifest(manifest, blobs) if manifest else [
        "manifest missing: sizes/VMAs not verified"]
    if problems:
        for problem in problems:
            print("warning: " + problem, file=sys.stderr)
        if manifest:
            return 3

    elf = build_elf(
        blobs[".text"], blobs[".rodata"], blobs[".data"],
        include_attributes=not args.no_attributes,
        hard_float=not args.no_hard_float,
    )
    out = pathlib.Path(args.output).expanduser().resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(elf)
    summary = {
        "carrier": str(out),
        "carrier_sha256": hashlib.sha256(elf).hexdigest(),
        "carrier_bytes": len(elf),
        "architecture": "ARM32 A32, little-endian, EABI5",
        "elf_flags": "0x%08x" % (EF_ARM_EABI5 | (
            EF_ARM_ABI_FLOAT_HARD
            if not args.no_hard_float else 0)),
        "hard_float": not args.no_hard_float,
        "arm_attributes": not args.no_attributes,
        "arm_attributes_declaration": (
            "Tag_CPU_arch=v7, Tag_CPU_arch_profile=A, Tag_FP_arch=VFPv3, "
            "Tag_ABI_VFP_args=hard" if not args.no_attributes else None),
        "note": "Wrapper ABI/ISA declarations are analysis-lane inputs, not "
                "a claim about the firmware's real ABI.",
        "sections": {
            ".text": {"vma": "0x%x" % TEXT_VMA,
                      "size": len(blobs[".text"]),
                      "sha256": hashlib.sha256(blobs[".text"]).hexdigest()},
            ".rodata": {"vma": "0x%x" % RODATA_VMA,
                        "size": len(blobs[".rodata"]),
                        "sha256": hashlib.sha256(blobs[".rodata"]).hexdigest()},
            ".data": {"vma": "0x%x" % DATA_VMA,
                      "size": len(blobs[".data"]),
                      "sha256": hashlib.sha256(blobs[".data"]).hexdigest()},
        },
        "mapping_symbol": "$a @ 0x%x" % TEXT_VMA,
        "open_firmware": str(root),
    }
    if args.metadata:
        meta_path = pathlib.Path(args.metadata).expanduser().resolve()
        meta_path.parent.mkdir(parents=True, exist_ok=True)
        meta_path.write_text(json.dumps(summary, indent=2) + "\n")
    print("wrote %s (%d bytes), sha256 %s" % (
        out, len(elf), summary["carrier_sha256"]))
    print("entry 0x%x; e_flags %s; .ARM.attributes=%s; $a mapping symbol" % (
        TEXT_VMA, summary["elf_flags"], summary["arm_attributes"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
