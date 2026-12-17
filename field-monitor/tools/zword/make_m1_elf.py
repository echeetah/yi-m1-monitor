#!/usr/bin/env python3
"""Build an ELF32/ARM analysis wrapper for zword from the trusted YI M1 sections.

The raw decompressed sections are not an executable format and zword's `inspect`
reports `unknown` for them. A plain ELF wrapper is also not enough: zword requires
a verified ARM32 code mode and otherwise says "has no verified ARM32 code mode".
The missing evidence is an ARM ELF mapping symbol ($a for A32). This script adds:

  .text   @ 0x00002000  (executable, A32)
  .rodata @ 0x0043f800  (read-only)
  .data   @ 0xc09b0000  (writable)
  .symtab/.strtab with a local NOTYPE mapping symbol `$a` at the start of .text

The outputs are derived analysis artifacts: do not commit them.
"""
import argparse
import hashlib
import json
import pathlib
import struct
import sys

TEXT_VMA = 0x2000
RODATA_VMA = 0x43F800
DATA_VMA = 0xC09B0000


def align(n, a):
    return (n + a - 1) & ~(a - 1)


def build_elf(text, rodata, data):
    off_text = 0x1000
    off_ro = align(off_text + len(text), 0x1000)
    off_data = align(off_ro + len(rodata), 0x1000)
    strtab = b"\0$a\0"
    off_str = align(off_data + len(data), 0x100)
    off_sym = align(off_str + len(strtab), 4)
    # null symbol, then local NOTYPE mapping symbol $a at the start of .text
    symtab = b"\0" * 16 + struct.pack(
        "<IIIBBH", 1, TEXT_VMA, 0, 0x00, 0, 1)
    off_shstr = align(off_sym + len(symtab), 0x100)
    shstr = b"\0.text\0.rodata\0.data\0.symtab\0.strtab\0.shstrtab\0"
    names = {".text": 1, ".rodata": 7, ".data": 15,
             ".symtab": 22, ".strtab": 30, ".shstrtab": 38}

    ehsize, phentsize, phnum = 52, 32, 3
    shentsize, shnum, shstrndx = 40, 7, 6
    phoff = ehsize
    shoff = align(phoff + phnum * phentsize, 16)
    ident = b"\x7fELF\x01\x01\x01\x00" + b"\0" * 8
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH", ident, 2, 40, 1, TEXT_VMA, phoff, shoff,
        0x05000000, ehsize, phentsize, phnum, shentsize, shnum, shstrndx)
    phb = b"".join([
        struct.pack("<8I", 1, off_text, TEXT_VMA, TEXT_VMA,
                    len(text), len(text), 5, 0x1000),
        struct.pack("<8I", 1, off_ro, RODATA_VMA, RODATA_VMA,
                    len(rodata), len(rodata), 4, 0x1000),
        struct.pack("<8I", 1, off_data, DATA_VMA, DATA_VMA,
                    len(data), len(data), 6, 0x1000),
    ])

    def shdr(name, typ, flags, addr, off, size, link=0, info=0,
             algn=4, entsize=0):
        return struct.pack("<10I", name, typ, flags, addr, off, size,
                           link, info, algn, entsize)

    shb = b"".join([
        shdr(0, 0, 0, 0, 0, 0),
        shdr(names[".text"], 1, 6, TEXT_VMA, off_text, len(text)),
        shdr(names[".rodata"], 1, 2, RODATA_VMA, off_ro, len(rodata)),
        shdr(names[".data"], 1, 3, DATA_VMA, off_data, len(data)),
        shdr(names[".symtab"], 2, 0, 0, off_sym, len(symtab),
             link=5, info=2, algn=4, entsize=16),
        shdr(names[".strtab"], 3, 0, 0, off_str, len(strtab), algn=1),
        shdr(names[".shstrtab"], 3, 0, 0, off_shstr, len(shstr), algn=1),
    ])
    buf = bytearray(off_shstr + len(shstr))
    buf[0:len(ehdr)] = ehdr
    buf[phoff:phoff + len(phb)] = phb
    buf[shoff:shoff + len(shb)] = shb
    buf[off_text:off_text + len(text)] = text
    buf[off_ro:off_ro + len(rodata)] = rodata
    buf[off_data:off_data + len(data)] = data
    buf[off_str:off_str + len(strtab)] = strtab
    buf[off_sym:off_sym + len(symtab)] = symtab
    buf[off_shstr:off_shstr + len(shstr)] = shstr
    return bytes(buf)


def validate_manifest(manifest, blobs):
    expected = {s["name"]: s for s in manifest.get("sections", [])}
    for name, vma in ((".text", TEXT_VMA), (".rodata", RODATA_VMA),
                      (".data", DATA_VMA)):
        rec = expected.get(name)
        if rec is None:
            print("manifest: section %s missing" % name, file=sys.stderr)
            return False
        if rec.get("vma") != vma:
            print("manifest: %s vma %s != %#x" % (name, rec.get("vma"), vma),
                  file=sys.stderr)
            return False
        if rec.get("output_length") != len(blobs[name]):
            print("manifest: %s length differs" % name, file=sys.stderr)
            return False
        got = hashlib.sha256(blobs[name]).hexdigest()
        if rec.get("output_sha256") != got:
            print("manifest: %s sha256 differs" % name, file=sys.stderr)
            return False
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--open-firmware", default="open-firmware",
                    help="path to open-firmware/ (default: ./open-firmware)")
    ap.add_argument("--output", default="/tmp/m1-firmware-arm32.elf")
    args = ap.parse_args()
    root = pathlib.Path(args.open_firmware)
    trusted = root / "derived" / "trusted"
    blobs = {name: (trusted / (name.lstrip(".") + ".decompressed")).read_bytes()
             for name in (".text", ".rodata", ".data")}
    manifest_path = trusted / "MANIFEST.json"
    if manifest_path.exists():
        manifest = json.loads(manifest_path.read_text())
        if not validate_manifest(manifest, blobs):
            return 1
    else:
        print("warning: MANIFEST.json missing, sizes/VMAs not verified",
              file=sys.stderr)
    elf = build_elf(blobs[".text"], blobs[".rodata"], blobs[".data"])
    out = pathlib.Path(args.output)
    out.write_bytes(elf)
    print("wrote %s (%d bytes), sha256 %s" %
          (out, len(elf), hashlib.sha256(elf).hexdigest()))
    print("entry 0x%x; .text/.rodata/.data marked with ARM $a mapping symbol"
          % TEXT_VMA)
    return 0


if __name__ == "__main__":
    sys.exit(main())
