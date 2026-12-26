#!/usr/bin/env python3
"""Host-only captures of the actual C renderer; Pillow is not a target dependency."""
from pathlib import Path
import io
import subprocess
from PIL import Image
root=Path(__file__).resolve().parents[1]
output=root/'previews'
output.mkdir(exist_ok=True)
def frame(w=800,h=480,page=0,online=1,solar=1440,house=350,battery=68,alerts=0,ms=0,ptt=0,room=0,mask=-1,sample=1):
    data=subprocess.check_output([str(root/'build/panel-preview'),*map(str,(w,h,page,online,1,solar,house,battery,alerts,ms,ptt,room,mask,sample))])
    return Image.open(io.BytesIO(data)).convert('RGB')
frame(ms=1000).save(output/'maison-800.png',optimize=True)
frame(w=1280,h=800,page=1,ms=1000).save(output/'voix-1280.png',optimize=True)
frame(page=1,ptt=1).save(output/'voix-appui-800.png',optimize=True)
frame(page=2).save(output/'medias-800.png',optimize=True)
frame(page=3,online=0).save(output/'etat-800.png',optimize=True)
frames=[]
for i in range(12):
    frames.append(frame(solar=1440+30*(i%4),house=350+10*(i%3),ms=i*180))
for press in (0,1):
    for i in range(8):
        frames.append(frame(page=1,ms=i*160,ptt=press))
frames.append(frame(online=0))
durations=[180]*12+[160]*16+[1600]
frames[0].save(output/'eidolon-satellite-demo.gif',save_all=True,append_images=frames[1:],duration=durations,loop=0,optimize=True)

# Independent room preferences, an actual clock and an example of a clock-only layout.
frame(page=4).save(output/'accueil-salon-800.png',optimize=True)
frame(w=1280,h=800,page=4,room=2).save(output/'accueil-chambre-1280.png',optimize=True)
frame(page=4,room=3).save(output/'accueil-bureau-800.png',optimize=True)
frame(page=5).save(output/'personnaliser-800.png',optimize=True)
frame(page=4,room=2,mask=0).save(output/'horloge-seule-800.png',optimize=True)
frames=[]
for room in (0,2,3):
    frames.extend(frame(page=4,room=room,ms=i*1000) for i in range(5))
frames.append(frame(page=5,room=3))
frames.extend(frame(page=4,room=2,mask=0,ms=i*1000) for i in range(4))
frames[0].save(output/'accueil-anime.gif',save_all=True,append_images=frames[1:],duration=[1000]*15+[3000]+[1000]*4,loop=0,optimize=True)
