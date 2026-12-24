#!/usr/bin/env python3
"""Regenerate the mascot preview from real host RGB565 frames (Pillow on PC)."""
from io import BytesIO
from pathlib import Path
import subprocess
from PIL import Image
from make_pug import W,H,POSES,draw_pose

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'previews'

def render(page,age):
    data=subprocess.check_output([str(ROOT/'build/panel-preview'),'800','480',str(page),
        '1','1','1440','350','68','0',str(age),'0','0','-1','1','1'])
    return Image.open(BytesIO(data)).convert('RGB')

def main():
    OUT.mkdir(exist_ok=True)
    frames=[render(4,i*200) for i in range(40)]
    frames[0].save(OUT/'carlin-anime.gif',save_all=True,append_images=frames[1:],
        duration=200,loop=0,optimize=True)
    render(5,6400).save(OUT/'carlin-personnalisation.png',optimize=True)
    sheet=Image.new('RGB',(W*len(POSES),H),(9,17,29))
    for i,pose in enumerate(POSES):
        im=draw_pose(pose)
        im.info['transparency']=0
        im=im.convert('RGBA')
        sheet.paste(im,(i*W,0),im)
    sheet.resize((sheet.width*4,sheet.height*4),Image.Resampling.NEAREST).save(
        OUT/'carlin-poses.png',optimize=True)

if __name__=='__main__':
    main()
