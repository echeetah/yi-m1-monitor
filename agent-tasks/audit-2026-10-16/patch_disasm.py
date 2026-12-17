from pathlib import Path
import capstone, hashlib, struct
root=Path(__file__).resolve().parents[2]
text=root/'agent-tasks/work/unpack_original/firmware.bin.0.00008192.decompressed'
b=text.read_bytes(); md=capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_ARM);md.detail=True
print('TARGET',text,'SIZE',len(b),'SHA256',hashlib.sha256(b).hexdigest())
for start,end in [(0xe9b4,0xeb88),(0xedc8,0xefa0),(0xefb0,0xf238),(0x155e0c,0x155ed8),(0xb1930,0xb1a78),(0x38788,0x38800),(0x371a40,0x371b40),(0x24e48,0x24e94),(0x163868,0x163908),(0x150348,0x1503e0),(0x86170,0x86200),(0x191a74,0x191a80),(0x1917d0,0x191880),(0xf280,0xf354),(0x15560c,0x155614),(0x38d958,0x38d9c0),(0x38d6bc,0x38d6e4),(0x3bfc58,0x3bfc5c),(0x3c3fa8,0x3c3fc8),(0x126180,0x12618c),(0x375734,0x375760),(0x386ac,0x386f0),(0x213bbc,0x213bd8),(0x213c54,0x213c64)]:
 print('\nRANGE',hex(start),hex(end))
 for i in md.disasm(b[start-0x2000:end-0x2000],start):
  extra=''
  for op in i.operands:
   if op.type==capstone.arm.ARM_OP_MEM and op.mem.base==capstone.arm.ARM_REG_PC:
    addr=i.address+8+op.mem.disp
    if 0x2000<=addr<=len(b)+0x2000-4: extra+=f' ; [0x{addr:08x}]=0x{struct.unpack_from("<I",b,addr-0x2000)[0]:08x}'
  print(f'{i.address:08x} {i.bytes.hex()} {i.mnemonic:8} {i.op_str}{extra}')
for name in ['led_heartbeat','intervalometer','nvram_stage']:
 p=root/f'agent-tasks/payloads/{name}.bin'; raw=p.read_bytes()
 print('\nPAYLOAD',name,'SIZE',len(raw),'SHA256',hashlib.sha256(raw).hexdigest())
 for i in md.disasm(raw,0x5f439c00):print(f'{i.address:08x} {i.bytes.hex()} {i.mnemonic:8} {i.op_str}')
 dbg=(root/f'agent-tasks/payloads/ESTEG_{name.upper()}.DBG').read_bytes()
 print('HEADER',repr(dbg[:-len(raw)]),'PAYLOAD_MATCH',dbg[-len(raw):]==raw)
