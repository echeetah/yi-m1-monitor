#!/usr/bin/env python3
"""Inspect existing recorded camera clips; never contacts the camera."""
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
FOLDER=ROOT/'yi-m1-remote-control/fable research/wifi-experiment-results/run_20260724_123309_clips_lens'
result=[]
for name in ['P7240003.MP4','P7240004.MP4']:
    p=FOLDER/name
    decoded=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_entries',
        'stream=codec_name,codec_type,width,height,profile,r_frame_rate,nb_frames,duration,sample_rate,channels',
        '-of','json',str(p)]))
    result.append({'path':str(p.relative_to(ROOT)),'size':p.stat().st_size,
        'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'ffprobe':decoded})
(Path(__file__).resolve().parent/'root_media.json').write_text(json.dumps(result,indent=2)+'\n')
print('Wrote root_media.json')
