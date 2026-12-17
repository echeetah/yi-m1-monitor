#!/usr/bin/env python3
"""Run the saved minimal codec probe and compare with the independent decoder."""
from pathlib import Path
import ast,json,subprocess
HERE=Path(__file__).resolve().parent
run=subprocess.run(['node',str(HERE/'repack_overlap_probe.js')],capture_output=True,text=True,check=True)
(HERE/'repack_overlap_probe.log').write_text(run.stdout+run.stderr)
tree=ast.parse((HERE/'repack_verify.py').read_text())
fn=next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name=='decode')
namespace={}
exec(compile(ast.Module(body=[fn],type_ignores=[]),'independent_decoder','exec'),namespace)
raw=(HERE/'repack_overlap_probe_input.bin').read_bytes()
compressed=(HERE/'repack_overlap_probe_compressed.bin').read_bytes()
decoded,consumed,overlap=namespace['decode'](compressed)
diffs=[i for i,(a,b) in enumerate(zip(raw,decoded)) if a!=b]
result={'input_length':len(raw),'decoded_length':len(decoded),'differing_common_bytes':len(diffs),
        'first_difference':diffs[:1],'expected_at4096':raw[4096:4114].hex(),
        'sequential_at4096':decoded[4096:4114].hex(),'overlap_tokens':overlap,
        'project_probe_stdout':run.stdout}
(HERE/'repack_overlap_probe.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result,indent=2))
