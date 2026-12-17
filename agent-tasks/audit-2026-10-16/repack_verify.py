#!/usr/bin/env python3
"""Read-only source audit; generated evidence stays under this audit directory."""
from pathlib import Path
import hashlib,json,re,struct
R=Path(__file__).resolve().parent.parent.parent
U=R/'agent-tasks/work/unpack_original'; P=R/'agent-tasks/work/patched'; A=Path(__file__).resolve().parent
sha=lambda b:hashlib.sha256(b).hexdigest()
def decode(src, n=None, snapshot=False, stop_zero=True, project_start=False):
    ring=bytearray(4096); w=4096-18; out=bytearray(); p=0; overlap=0
    level=0
    def read_ring(index):
        if project_start and level<4096:
            if not level: raise ValueError("Reference before first literal")
            shift=w-level
            def jsmod(a,b): return a%b if a>=0 else -((-a)%b)
            index=jsmod(jsmod(index-shift,4096),level)+shift+4096
        return ring[index&4095]
    while p<len(src) and (n is None or len(out)<n):
        flags=src[p]; p+=1
        if stop_zero and flags==0 and src[p:p+16]==bytes(16):break
        for bit in range(8):
            if n is not None and len(out)>=n:break
            if p>=len(src): return bytes(out),p,overlap
            if flags>>bit&1:
                x=src[p];p+=1;out.append(x);ring[w]=x;w=(w+1)&4095;level=min(level+1,4096)
            else:
                if p+2>len(src):return bytes(out),p,overlap
                i=src[p]|((src[p+1]&240)<<4); l=(src[p+1]&15)+3;p+=2
                overlap+=int(((w-i)&4095)<l)
                saved=[read_ring(i+k) for k in range(l)] if snapshot else None
                for k in range(l):
                    x=saved[k] if saved is not None else read_ring(i+k)
                    out.append(x);ring[w]=x;w=(w+1)&4095;level=min(level+1,4096)
    return bytes(out),p,overlap
result={'files':{},'sections':{},'decode':{},'preserved':{},'patches':[]}
for name,p in [('original',U/'firmware.bin'),('research_original',R/'research/YI-M1-firmware-3.2-int/3.2-int/firmware.bin'),('patched',P/'firmware.bin'),('patched_text',P/'firmware.bin.0.00008192.decompressed')]:
 b=p.read_bytes();result['files'][name]={'size':len(b),'sha256':sha(b)}
 if name in ['original','patched']:
  off=0;secs=[]
  while off<len(b):
   h=b[off:off+256].decode('ascii');n=int(re.search(r'LENGTH=(\d+)',h)[1]); sm=int(re.search(r'SUM=(\d+)',h)[1]);d=b[off+256:off+256+n]
   secs.append({'header_offset':off,'body_offset':off+256,'length':n,'header':h.strip(),'header_SUM':sm,'calculated_SUM':sum(d)&0xffffffff,'sha256':sha(d)})
   off+=256+n
  result['sections'][name]=secs
original=(U/'firmware.bin').read_bytes();patched=(P/'firmware.bin').read_bytes()
for name,a,b in [('sub0',256,256+4096),('sub1',256+4096,256+8192),('rodata+data+remaining_sections',256+3127296,len(original))]:result['preserved'][name]={'range':[a,b],'equal':original[a:b]==patched[a:b]}
for name,src,ref in [('original_text',original[256+8192:256+3127296],(U/'firmware.bin.0.00008192.decompressed').read_bytes()),('patched_text',patched[256+8192:256+3127296],(P/'firmware.bin.0.00008192.decompressed').read_bytes()),('original_rodata',original[256+3127296:256+7251968],(U/'firmware.bin.0.03127296.decompressed').read_bytes()),('original_data',original[256+7251968:256+7370752],(U/'firmware.bin.0.07251968.decompressed').read_bytes())]:
 for snapshot,project_start in [(False,False),(True,False),(True,True)]:
  out,consumed,overlap=decode(src,snapshot=snapshot,project_start=project_start)
  key=name+('_project' if project_start else ('_snapshot' if snapshot else '_sequential'))
  diffs=[i for i,(a,b) in enumerate(zip(out,ref)) if a!=b]
  result['decode'][key]={'length':len(out),'reference_length':len(ref),'sha256':sha(out),'equal':out==ref,'prefix_equal':out[:len(ref)]==ref,'extra_tail_hex':out[len(ref):].hex(),'consumed':consumed,'overlap_tokens':overlap,'differing_common_bytes':len(diffs),'first_difference':diffs[:1]}
  (A/('repack_'+key+'.decompressed')).write_bytes(out)
# Static patches actually present: execute no patcher code.
import ast
mod=ast.parse((R/'agent-tasks/firmware_patcher.py').read_text())
# all patch addresses are static tuple heads
for node in ast.walk(mod):
 if isinstance(node,ast.Tuple) and len(node.elts)==5 and isinstance(node.elts[0],ast.Constant) and isinstance(node.elts[0].value,int):
  addr=node.elts[0].value;n=len(bytes.fromhex(node.elts[1].args[0].value));a=addr-8192
  o=(U/'firmware.bin.0.00008192.decompressed').read_bytes()[a:a+n];p=(P/'firmware.bin.0.00008192.decompressed').read_bytes()[a:a+n]
  result['patches'].append({'vma':hex(addr),'offset':hex(a),'original':o.hex(),'patched':p.hex(),'declared_patch':node.elts[2].args[0].value,'matches_declared':p.hex()==node.elts[2].args[0].value})
(A/'repack_verify.json').write_text(json.dumps(result,indent=2))
print(json.dumps(result,indent=2))
