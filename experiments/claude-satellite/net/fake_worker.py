#!/usr/bin/env python3
"""Faux travailleurs hostiles ou défaillants pour le banc d'intégration (Claude).
Usage : fake_worker.py MODE --session N --setup-ms MS …  (mêmes arguments que sat-netd)
Lit fd 3, écrit fd 4 (enregistrements de 64 octets, sat_ipc.h)."""
import os, struct, sys, time
mode = sys.argv[1]; sess = int(sys.argv[3])
def rec(t, d=b"", s=None, ln=None):
    s = sess if s is None else s
    r = bytes([t, len(d) if ln is None else ln]) + struct.pack(">H", s) + d
    return r + b"\0" * (64 - len(r))
def w(b): os.write(4, b)
if mode == "mute":        time.sleep(60)                                   # muet avant authentification
elif mode == "die":       w(rec(1)); time.sleep(0.3); sys.exit(0)          # meurt après AUTH_OK
elif mode == "badtype":   w(rec(1)); w(rec(42))
elif mode == "short":     w(rec(1)); time.sleep(0.2); w(b"\x02\x0c\x00")   # enregistrement tronqué
elif mode == "flood":     w(rec(1)); [w(rec(1)) for _ in range(200)]; time.sleep(5)
elif mode == "session":   w(rec(1, s=sess ^ 0x100))                        # réponse d'une autre (ancienne) session
elif mode == "unsolicited":
    w(rec(1)); os.read(3, 64)                                              # lit HELLO…
    w(rec(2, struct.pack(">4sBBHI", b"EDL1", 2, 0, 2, 1) + b"\x01\x01"))       # …répond, puis
    w(rec(2, struct.pack(">4sBBHI", b"EDL1", 2, 0, 2, 1) + b"\x01\x01")); time.sleep(5)   # réponse en trop
elif mode == "padding":   w(rec(1)[:63] + b"\x01")                        # remplissage non nul
elif mode == "badframe":  w(rec(1)); os.read(3, 64); w(rec(2, b"NOTEDL1FRAME"))   # trame invalide
elif mode == "stall":     w(rec(1)); os.read(3, 64); time.sleep(60)         # authentifié puis muet en lecture
time.sleep(60)
