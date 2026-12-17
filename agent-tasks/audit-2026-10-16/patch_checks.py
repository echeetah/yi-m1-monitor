"""Offline checks only. Writes uniquely-prefixed evidence under this directory."""
from pathlib import Path
import ast,ctypes,hashlib,json,subprocess,struct
root=Path(__file__).resolve().parents[2]; out=Path(__file__).resolve().parent
code=(root/'agent-tasks/payloads/build_esteg_payloads.py').read_text()
a=ast.parse(code); payloads=next(ast.literal_eval(n.value) for n in a.body if isinstance(n,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='PAYLOADS' for t in n.targets))
results={'note':'Host libc parsing corroborates base-10 strtol behavior; no camera code executed. Disassembly must be bound to its precise decompressed artifact.'}
libc=ctypes.CDLL(None);libc.strtol.argtypes=[ctypes.c_char_p,ctypes.POINTER(ctypes.c_char_p),ctypes.c_int];libc.strtol.restype=ctypes.c_long
results['payloads']=[]
for p in payloads:
 name=p['name'];source=out/f'patch_{name}.s';obj=out/f'patch_{name}.o';binary=out/f'patch_{name}.bin'
 source.write_text(p['source'])
 subprocess.run(['arm-none-eabi-as','-mcpu=arm926ej-s',str(source),'-o',str(obj)],check=True)
 subprocess.run(['arm-none-eabi-objcopy','-O','binary',str(obj),str(binary)],check=True)
 raw=(root/f'agent-tasks/payloads/{name}.bin').read_bytes();dbg=(root/f'agent-tasks/payloads/ESTEG_{name.upper()}.DBG').read_bytes();header,body=dbg.split(b'$data=',1)
 size=header.split(b'$datasize=',1)[1].splitlines()[0];end=ctypes.c_char_p();value=libc.strtol(size,ctypes.byref(end),10)
 results['payloads'].append({'name':name,'raw_bytes':len(raw),'raw_sha256':hashlib.sha256(raw).hexdigest(),'rebuild_identical':binary.read_bytes()==raw,'dbg_body_identical':body==raw,'datasize_literal':size.decode(),'base10_parse':value,'unparsed_suffix':end.value.decode()})
text=(root/'agent-tasks/work/unpack_original/firmware.bin.0.00008192.decompressed').read_bytes()
results['text_sha256']=hashlib.sha256(text).hexdigest();results['branch_candidates']={}
for target in [0x1165e0,0x38788,0x2152d8,0x371a88,0x155e0c]:
 hits=[]
 for off in range(0,len(text)-3,4):
  w=struct.unpack_from('<I',text,off)[0]
  if (w&0x0e000000)!=0x0a000000:continue
  imm=w&0xffffff;imm=imm-0x1000000 if imm&0x800000 else imm
  if off+0x2008+imm*4==target:hits.append(hex(off+0x2000))
 results['branch_candidates'][hex(target)]=hits
sec=(root/'agent-tasks/work/unpack_original/firmware.bin.0.00004096').read_bytes()
results['secinfo_data_context']=[]
for word in [b'.data\x00',struct.pack('<I',0xc09b0000)]:
 start=0
 while True:
  pos=sec.find(word,start)
  if pos<0:break
  results['secinfo_data_context'].append({'match':word.hex(),'offset':hex(pos),'hex_context':sec[max(0,pos-16):pos+48].hex()});start=pos+1
sequential=(out/'repack_original_text_sequential.decompressed').read_bytes()
results['sequential_text_sha256']=hashlib.sha256(sequential).hexdigest()
ranges=[(0xe9b4,0xeb88),(0xedc8,0xeeec),(0x191a74,0x191a80),(0x1917d0,0x191960),(0x155e0c,0x155e1c),(0x15560c,0x155614),(0x371a88,0x371ac0),(0x38d958,0x38d9c0),(0x38d6bc,0x38d6e4),(0x3bfc58,0x3bfc5c),(0x3c3fa8,0x3c3fc8),(0x126180,0x12618c),(0x375734,0x375760),(0x386ac,0x386f0),(0x213bbc,0x213bd8),(0x213c54,0x213c64)]
results['decompression_model_comparison']=[{'start':hex(a),'end_exclusive':hex(z),'different_bytes':sum(x!=y for x,y in zip(text[a-0x2000:z-0x2000],sequential[a-0x2000:z-0x2000]))} for a,z in ranges]
ns={'__name__':'audit_read_only'};exec(compile((root/'agent-tasks/firmware_patcher.py').read_text(),'firmware_patcher.py','exec'),ns)
results['patches']=[]
for v,orig,patched,name,expected in ns['PATCHES']:
 o=v-0x2000
 results['patches'].append({'vma':hex(v),'original_matches_existing_dump':text[o:o+len(orig)]==orig,'original_matches_sequential_model':sequential[o:o+len(orig)]==orig,'patched_bytes':patched.hex(),'name':name})
(out/'patch_checks.json').write_text(json.dumps(results,ensure_ascii=False,indent=2)+'\n');print(json.dumps(results,ensure_ascii=False,indent=2))
