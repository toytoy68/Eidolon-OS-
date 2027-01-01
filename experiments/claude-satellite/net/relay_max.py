#!/usr/bin/env python3
"""Relais de labo de GPT (pi_relay.py, NON modifié) avec une image « détaillée »
au maximum autorisé : 320×240 RGB565 multicolore (RLE inefficace → RAW,
3 658 fragments). Banc Claude seulement, données fictives.
Usage : relay_max.py GPT_RELAY_DIR [arguments de pi_relay.py…]"""
import struct, sys
sys.path.insert(0, sys.argv[1])
import pi_relay, visual_codec
def lab_detail_max():
    w, h = visual_codec.MAX_W, visual_codec.MAX_H
    raw = bytearray()
    for y in range(h):
        for x in range(w):
            raw += struct.pack("!H", visual_codec.rgb565((x * 13 + y * 7) % 256, (x * 11 + y * 17) % 256, (x * 19 + y * 3) % 256))
    return w, h, bytes(raw)
pi_relay.lab_detail = lab_detail_max
sys.argv = ["pi_relay.py"] + sys.argv[2:]
pi_relay.main()
