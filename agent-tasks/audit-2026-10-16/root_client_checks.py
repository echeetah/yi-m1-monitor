#!/usr/bin/env python3
"""Offline checks of the literal published SDK code. All networking is mocked."""
from pathlib import Path
import ast, re, json, urllib.request, urllib.error, socket, struct
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[2]
doc=(ROOT/'agent-tasks/work/track12_http_liveview_api.md').read_text()
block=next(s for s in re.findall(r'```python\n(.*?)```',doc,re.S) if 'class YiM1Camera:' in s)
tree=ast.parse(block)
tree.body=[n for n in tree.body if isinstance(n,(ast.Import,ast.ImportFrom,ast.ClassDef))]
ns={}
exec(compile(tree,'published_SDK','exec'),ns)
Camera=ns['YiM1Camera']
class Response:
    status=200
    headers={'Content-Type':'text/html'}
    def __init__(self,body): self.body=body
    def __enter__(self): return self
    def __exit__(self,*args): pass
    def read(self): return self.body

results={}
with patch.object(urllib.request,'urlopen',return_value=Response(b'{"code":1515}')):
    try: Camera().connect()
    except Exception as e: results['busy1515']=f'{type(e).__name__}: {e}'
with patch.object(urllib.request,'urlopen',return_value=Response(b'<html>not a media file</html>')):
    results['http200_html_download_returned_bytes']=Camera().download_file('dummy').decode()
with patch.object(urllib.request,'urlopen',side_effect=urllib.error.HTTPError('http://offline',404,'not found',{},None)):
    try: Camera().download_file('dummy')
    except Exception as e: results['http404_download']=type(e).__name__
results['late_frame_guard_present']=bool(re.search(r'frame_idx\s*<\s*(?:self\.)?current_frame',block))
def packet(frame,part):
    data=b'{}'+bytes(2046)+f'jpeg{frame}'.encode()
    pieces=[data[:1024],data[1024:]]
    return struct.pack('>III',frame,2,part)+pieces[part]
def replay(sequence):
    cam=Camera(); cam._lv_running=True; frames=[]
    cam.on_frame=lambda jpeg,meta: frames.append(jpeg.decode())
    class FakeSocket:
        def recvfrom(self,n):
            if sequence: return packet(*sequence.pop(0)),('offline',0)
            cam._lv_running=False
            raise socket.timeout()
    cam._udp_sock=FakeSocket()
    cam._liveview_worker()
    return frames
results['reassembly_control']=replay([(10,0),(10,1),(11,0),(12,0),(11,1)])
results['reassembly_with_late_completed_frame']=replay([(10,0),(10,1),(11,0),(10,0),(12,0),(11,1)])
print(json.dumps(results,indent=2,ensure_ascii=False))
