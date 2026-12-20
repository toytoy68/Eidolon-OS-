"""EDL1 visual extension, bounded producer-side codec. No client file/URL access.

RGB565 big-endian input, optional lossless run-length packing. Only local,
explicitly supplied files via image_file(); no Pillow import in normal relay.
"""
import struct
import zlib

MAX_W, MAX_H = 320, 240
MAX_PIXELS = MAX_W * MAX_H
MAX_SOURCE_BYTES = 8 * 1024 * 1024
MAX_SOURCE_PIXELS = 16_000_000


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def chart(style, unit, start, step, values):
    n = len(values)
    if style not in (1, 2) or unit not in (1, 2, 3) or not 2 <= n <= 12 or not 0 <= start <= 23 or not 1 <= step <= 23 or start + (n-1)*step > 23:
        raise ValueError("chart schema")
    lo, hi = {1:(0,30000), 2:(-500,800), 3:(0,100)}[unit]
    if any(type(v) is not int or not lo <= v <= hi for v in values):
        raise ValueError("chart value")
    return bytes([4,style,unit,n,start,step])+struct.pack("!"+"h"*n,*values)


def image_frames(w, h, raw):
    if not 1 <= w <= MAX_W or not 1 <= h <= MAX_H or len(raw) != 2*w*h:
        raise ValueError("raster dimensions/length")
    # Encode runs as (count 1..255, high, low). Select using frame count,
    # not compression ratio alone. No arbitrary compressed formats on ARM.
    runs = bytearray()
    last, n = None, 0
    for i in range(0,len(raw),2):
        pixel=raw[i:i+2]
        if pixel==last and n<255:
            n+=1
        else:
            if n:
                runs.extend(bytes([n])+last)
            last,n=pixel,1
    if n:
        runs.extend(bytes([n])+last)
    rle = (len(runs)+41)//42 < (len(raw)+41)//42
    yield struct.pack("!BHHBI",5,w,h,2 if rle else 1,zlib.crc32(raw))
    source=runs if rle else raw
    offset=0
    for i in range(0,len(source),42):
        data=source[i:i+42]
        yield struct.pack("!BI",6,offset)+data
        offset+=sum(data[::3]) if rle else len(data)//2
    assert offset==w*h
    yield b"\x07"


def image_file(path):
    """Offline local file conversion only (PNG/JPEG). Bounded source decode.
    Caller chooses path; EDL1 cannot supply it. Pillow is optional on Pi."""
    from io import BytesIO
    from PIL import Image, ImageOps
    with open(path,"rb") as f:
        blob=f.read(MAX_SOURCE_BYTES+1)
    if len(blob)>MAX_SOURCE_BYTES:
        raise ValueError("file size")
    with Image.open(BytesIO(blob)) as im:
        if im.format not in ("PNG","JPEG") or im.width*im.height>MAX_SOURCE_PIXELS or getattr(im,"n_frames",1)!=1:
            raise ValueError("source format/size")
        im.verify()
    with Image.open(BytesIO(blob)) as im:
        im=ImageOps.exif_transpose(im)
        im.thumbnail((MAX_W,MAX_H),Image.Resampling.LANCZOS)
        rgba=im.convert("RGBA")
        bg=Image.new("RGBA",rgba.size,(9,17,29,255))
        bg.alpha_composite(rgba)
        rgb=bg.convert("RGB")
        raw=bytearray()
        pixels=rgb.tobytes()
        for i in range(0,len(pixels),3):
            raw.extend(struct.pack("!H",rgb565(*pixels[i:i+3])))
        return rgb.width,rgb.height,bytes(raw)


def lab_image():
    """Deterministic fictitious illustration of a house with solar panels."""
    w,h=160,100
    raw=bytearray()
    for y in range(h):
        for x in range(w):
            color=(33,75,105) if y<75 else (40,96,76)
            if (x-128)**2+(y-18)**2<100:
                color=(255,194,88)
            if 35<=x<123 and 47<=y<84:
                color=(207,217,220)
            if 18<=y<=49 and abs(x-79)<=((y-18)*56)//31:
                color=(74,92,112)
            if 47<=x<=78 and 38<=y<=48 and (x-47)%11!=0 and (y-38)%5!=0:
                color=(57,148,220)
            if 90<=x<=112 and 38<=y<=48 and (x-90)%11!=0 and (y-38)%5!=0:
                color=(57,148,220)
            if 44<=x<62 and 56<=y<69:
                color=(255,194,88) if x not in (52,53) and y!=62 else (82,111,127)
            if 95<=x<113 and 56<=y<69:
                color=(255,194,88) if x not in (103,104) and y!=62 else (82,111,127)
            if 73<=x<86 and 62<=y<84:
                color=(34,58,75)
            if 76<=x<83 and y>=84:
                color=(158,167,155)
            raw.extend(struct.pack("!H",rgb565(*color)))
    return w,h,bytes(raw)


def lab_detail():
    """Fictitious multi-color raster (forces raw, not RLE)."""
    w,h=64,40
    raw=bytearray()
    for y in range(h):
        for x in range(w):
            raw.extend(struct.pack("!H",rgb565((x*13+y*7)%256,(x*11+y*17)%256,(x*19+y*3)%256)))
    return w,h,bytes(raw)
