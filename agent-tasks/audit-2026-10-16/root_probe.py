#!/usr/bin/env python3
"""Read-only independent probes. No camera access. Run from any directory."""
from pathlib import Path
import hashlib, struct, uuid
import capstone
from capstone.arm import ARM_OP_MEM, ARM_REG_PC

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / 'research/YI-M1-firmware-3.2-int/3.2-int'
SECTIONS = [(0x2000,'firmware.bin.0.00008192.decompressed'),
            (0x43f800,'firmware.bin.0.03127296.decompressed'),
            (0xc09b0000,'firmware.bin.0.07251968.decompressed')]
blobs = [(base, name, (FW/name).read_bytes()) for base,name in SECTIONS]
def read(addr,n):
    for base,name,b in blobs:
        if base <= addr and addr+n <= base+len(b):
            return b[addr-base:addr-base+n]
    raise ValueError(hex(addr))
def word(addr): return struct.unpack('<I',read(addr,4))[0]
def cstr(addr):
    try: return read(addr,96).split(b'\0',1)[0].decode('ascii',errors='backslashreplace')
    except ValueError: return '<unmapped>'
md = capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_ARM)
md.detail=True
def disasm(a,b):
    print(f'\n## VMA 0x{a:08x}..0x{b:08x}, .text offset 0x{a-0x2000:x}')
    for ins in md.disasm(read(a,b-a),a):
        tail=''
        for op in ins.operands:
            if op.type==ARM_OP_MEM and op.mem.base==ARM_REG_PC and not op.mem.index:
                lit=ins.address+8+op.mem.disp
                try: tail+=f' ; literal@0x{lit:x}=0x{word(lit):08x}'
                except ValueError: pass
        print(f'{ins.address:08x} off={ins.address-0x2000:08x} {ins.bytes.hex():8s} {ins.mnemonic:8s} {ins.op_str}{tail}')

print('CAPSTONE',capstone.__version__)
for base,name,b in blobs:
    print(name,'VMA',hex(base),'size',len(b),'SHA256',hashlib.sha256(b).hexdigest())
print('\n## GATT descriptors: UUID stored in reverse byte order then 3 opaque words (no semantics assumed)')
for i in range(12):
    a=0xc09c3828+28*i
    b=read(a,28)
    print(hex(a),f'offset=0x{a-0xc09b0000:x}', b.hex(),str(uuid.UUID(bytes=b[:16][::-1])),*[hex(x) for x in struct.unpack('<3I',b[16:])])
for a,b in [(0x163d78,0x163db0),(0x163f10,0x163f30),(0x163bbc,0x163c34),
            (0x150190,0x150300),(0x24e3c,0x24f98),(0xe718,0xe884),
            (0x2eac,0x2fe8),(0x198bbc,0x198c48),(0x195690,0x195740),
            (0x195e74,0x195f28),(0x1412c,0x14210),(0x21254,0x212c4),
            (0x1503d0,0x1505f0),(0x1505f0,0x150688),
            (0xe850,0xe99c),(0x3f25dc,0x3f25f8),
            (0x163e44,0x163eac),(0x163f40,0x163f80),
            (0x15641c,0x156484)]:
    disasm(a,b)
print('\n## HTTP command table, decode pointer pairs')
for i in range(45):
    a=0x6b86ac+i*8
    p,h=struct.unpack('<II',read(a,8))
    print(i,hex(a),read(a,8).hex(),hex(p),cstr(p),hex(h))
print('\n## Positive-controlled literal search in the three decompressed sections')
for needle in [b'Resolution\0',b'WIFIDUMP.SDK\0',b'CARD,ALL\0',b'CARD,CMD\0',b'UART.SDK\0',b'XXXX CORPORATION\0']:
    hits=[]
    for base,name,blob in blobs:
        at=0
        while True:
            i=blob.find(needle,at)
            if i<0: break
            hits.append((name,hex(i),hex(base+i)));at=i+1
    print(repr(needle),hits)
