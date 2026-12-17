#!/usr/bin/env python3
"""Read-only claim verification. Requires capstone; exiftool/ffprobe optional.
Run from repository root: python3 agent-tasks/audit-2026-10-16/claims_reproduce.py
Sequential-model files supplied by repack_boot_audit are compared, not assumed canonical.
Erratum 2026-10-17: PTBL records are six words / 24 bytes, not seven / 28.
"""
from pathlib import Path
import struct,hashlib,json,subprocess,shutil
from capstone import Cs,CS_ARCH_ARM,CS_MODE_ARM
ROOT=Path(__file__).resolve().parents[2]; OUT=Path(__file__).resolve().parent
F=ROOT/'research/YI-M1-firmware-3.2-int/3.2-int'
T=(F/'firmware.bin.0.00008192.decompressed').read_bytes();R=(F/'firmware.bin.0.03127296.decompressed').read_bytes()
ST=(OUT/'repack_original_text_sequential.decompressed').read_bytes() if (OUT/'repack_original_text_sequential.decompressed').exists() else None
SR=(OUT/'repack_original_rodata_sequential.decompressed').read_bytes() if (OUT/'repack_original_rodata_sequential.decompressed').exists() else None
ranges=[(0xee84,0xeee8),(0xbc830,0xbc918),(0xbfa20,0xbfc20),(0x3171e8,0x3171f8),(0x1902d0,0x190344),(0x3d34f4,0x3d3504),(0x337b80,0x337d20),(0x3d8d58,0x3d8d98),(0x38d958,0x38d9c0),(0x371a88,0x371ac0),(0x2420,0x24c8),(0x27c0,0x2834),(0x3c2eb4,0x3c2ee4),(0x3c54e8,0x3c5570),(0x231f68,0x232024),(0x283cd8,0x283ce8),(0x399964,0x399ad4),(0x19c18,0x19c24),(0x3478c,0x34920),(0x3d2dc0,0x3d2e70),(0x3fe6fc,0x3fe740),(0x4006fc,0x400784),(0xdc618,0xdc780)]
md=Cs(CS_ARCH_ARM,CS_MODE_ARM);md.skipdata=True
res={'identities':[],'range_model_differences':[],'literals':[],'iso_tables':{},'ptbl_records':[],'secinfo_records':[],'dng':[]}
for f in [F/'firmware.bin',F/'firmware.bin.2.IPL',F/'firmware.bin.3.PTBL',F/'firmware.bin.0.00004096',F/'firmware.bin.0.00008192.decompressed',F/'firmware.bin.0.03127296.decompressed']+[OUT/n for n in ['repack_original_text_sequential.decompressed','repack_original_rodata_sequential.decompressed'] if (OUT/n).exists()]:
 b=f.read_bytes();res['identities'].append({'path':str(f.relative_to(ROOT)),'size':len(b),'sha256':hashlib.sha256(b).hexdigest()})
with (OUT/'claims_disassembly.txt').open('w') as out:
 for a,b in ranges:
  print(f'\nRANGE VMA {a:#x}..{b:#x}; file offset {a-0x2000:#x}..{b-0x2000:#x}',file=out)
  if ST is not None:res['range_model_differences'].append({'start':hex(a),'end':hex(b),'diff_bytes':sum(x!=y for x,y in zip(T[a-0x2000:b-0x2000],ST[a-0x2000:b-0x2000]))})
  for q in md.disasm(T[a-0x2000:b-0x2000],a): print(f'{q.address:08x} {q.bytes.hex()} {q.mnemonic:9s} {q.op_str}',file=out)
for address in [0xbc8e8,0x283e24,0x2d7e4,0x399ae8]:
 res['literals'].append({'vma':hex(address),'file_offset':hex(address-0x2000),'bytes':T[address-0x2000:address-0x2000+4].hex(),'u32':hex(struct.unpack_from('<I',T,address-0x2000)[0])})
for label,blob in [('project_dump',R),('sequential_model',SR)]:
 if blob is None:continue
 entries=[]
 for j in range(12):
  a=0x5313cc+j*8;value,ptr=struct.unpack_from('<II',blob,a-0x43f800);entries.append({'vma':hex(a),'file_offset':hex(a-0x43f800),'u32':hex(value),'string_ptr':hex(ptr),'text':blob[ptr-0x43f800:].split(b'\0')[0].decode('ascii')})
 res['iso_tables'][label]=entries
 res.setdefault('sensor_table_model_bytes',{})[label]=blob[0x8715d0-0x43f800:0x8715d0-0x43f800+12].hex(' ')
 res.setdefault('dng_template_model_bytes',{})[label]=blob[0x532f00-0x43f800:0x533000-0x43f800].hex(' ')
 res.setdefault('maker_literal_string',{})[label]=blob[0x53329f-0x43f800:0x53329f-0x43f800+17].decode('ascii')
p=(F/'firmware.bin.3.PTBL').read_bytes()
for j in range(13):
 off=12+j*24;v=struct.unpack_from('<6I',p,off);res['ptbl_records'].append({'index':j,'offset':hex(off),'bytes':p[off:off+24].hex(),'words':[hex(x) for x in v]})
s=(F/'firmware.bin.0.00004096').read_bytes()
for name in [b'.subcpu_OEM',b'.lens_cpu',b'.xc_subcpu',b'.media_init_data',b'.camadj',b'.camdef']:
 at=s.index(name);v=struct.unpack_from('<6I',s,at-24);res['secinfo_records'].append({'name':name.decode(),'record_offset':hex(at-24),'name_offset':hex(at),'words':[hex(x) for x in v]})
# Minimal independent TIFF walker, retain original entry offsets and payload bytes.
for fname in ['P7070474.DNG','P7060630.DNG']:
 path=ROOT/'research'/fname;b=path.read_bytes();endian='<' if b[:2]==b'II' else '>';u16=lambda o:struct.unpack_from(endian+'H',b,o)[0];u32=lambda o:struct.unpack_from(endian+'I',b,o)[0]
 seen=set();records=[];sizes={1:1,2:1,3:2,4:4,5:8,7:1,9:4,10:8}
 def walk(off):
  if not off or off in seen:return
  seen.add(off);count=u16(off)
  for j in range(count):
   entry=off+2+12*j;tag=u16(entry);typ=u16(entry+2);n=u32(entry+4);sz=sizes.get(typ,1)*n;dataoff=entry+8 if sz<=4 else u32(entry+8);payload=b[dataoff:dataoff+sz]
   if tag in [256,257,258,259,273,279,33421,33422,50706,50707,50714,50717,50720,37500]:records.append({'ifd_offset':hex(off),'entry_offset':hex(entry),'tag':hex(tag),'type':typ,'count':n,'data_offset':hex(dataoff),'bytes':payload[:128].hex(),'size':sz})
   if tag in [330,34665,34853]:
    for k in range(n):walk(struct.unpack_from(endian+'I',payload,k*4)[0])
  walk(u32(off+2+12*count))
 walk(u32(4));res['dng'].append({'path':str(path.relative_to(ROOT)),'size':len(b),'sha256':hashlib.sha256(b).hexdigest(),'byte_order':b[:2].decode(),'tags':records})
(OUT/'claims_data.json').write_text(json.dumps(res,indent=2,ensure_ascii=False)+'\n')
if shutil.which('exiftool'):
 cmd=['exiftool','-G1','-s','-n','-BitsPerSample','-WhiteLevel','-BlackLevel','-CFARepeatPatternDim','-CFAPattern2','-DNGVersion','-DNGBackwardVersion','-ImageWidth','-ImageHeight','-DefaultCropSize','-Compression','-StripByteCounts','-StripOffsets']+[str(ROOT/'research'/n) for n in ['P7070474.DNG','P7060630.DNG']]
 (OUT/'claims_exiftool.txt').write_text(subprocess.check_output(cmd,text=True))
if shutil.which('ffprobe'):
 path=ROOT/'yi-m1-remote-control/fable research/wifi-experiment-results/run_20260724_123309_clips_lens/P7240004.MP4'
 (OUT/'claims_ffprobe.json').write_text(subprocess.check_output(['ffprobe','-v','quiet','-show_streams','-of','json',str(path)],text=True))
print('Wrote claims_data.json, claims_disassembly.txt, claims_exiftool.txt and claims_ffprobe.json')
