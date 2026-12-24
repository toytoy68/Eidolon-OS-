#!/usr/bin/env python3
"""boot.img v0 SYNTHÉTIQUE pour tester kconfig_gate --bootimg (aucun vrai noyau).
Le « zImage » porte l'en-tête ARM réel (magique 0x016F2818 à 0x24, début/fin à
0x28/0x2C) suivi d'un flux gzip unique contenant la configuration IKCONFIG.
Usage : mkfakeboot.py CONFIG RAMDISK CMDLINE SORTIE [--no-ikconfig] [--zimage-out F]
Variantes de la revue GPT 7894791269 (cas acceptés à tort par la v2) :
  --extra-cmdline TXT   champ extra_cmdline (608, 1024 o) rempli
  --second N            second_size = N, second_addr non nul, sans charge
  --trailing TXT        octets après le dernier remplissage
  --plain-ikconfig CFG  IKCONFIG conforme EN CLAIR avant le flux gzip, la vraie
                        configuration (CONFIG) restant dans le flux
  --appended-dtb        octets « DTB » ajoutés au zImage (taille ≠ fin-début)"""
import gzip, struct, sys
a = sys.argv[1:]
cfg, rd, cmd, out = a[:4]
opt = lambda k: a[a.index(k) + 1] if k in a else None
ik = lambda c: b"IKCFG_ST" + gzip.compress(open(c, "rb").read(), mtime=0) + b"IKCFG_ED"
payload = b"vmlinux synthetique " * 10 + (b"" if "--no-ikconfig" in a else ik(cfg)) + b"fin"
body = (ik(opt("--plain-ikconfig")) if opt("--plain-ikconfig") else b"") + gzip.compress(payload, mtime=0)
size = 0x30 + len(body)
kernel = b"\0" * 0x24 + struct.pack("<III", 0x016F2818, 0, size) + body
if "--appended-dtb" in a:
    kernel += b"\xd0\x0d\xfe\xed" + b"\0" * 60
if opt("--zimage-out"):
    open(opt("--zimage-out"), "wb").write(kernel)
ramdisk = open(rd, "rb").read(); ps = 2048
ss = int(opt("--second")) if opt("--second") else 0
hdr = b"ANDROID!" + struct.pack("<10I", len(kernel), 0x10008000, len(ramdisk), 0x11000000, ss, 0x10F00000 if ss else 0,
                                0x10000100, ps, 0, 0)
extra = (opt("--extra-cmdline") or "").encode()
hdr += b"\0" * 16 + cmd.encode().ljust(512, b"\0") + b"\0" * 32 + extra.ljust(1024, b"\0")
pad = lambda b: b + b"\0" * ((-len(b)) % ps)
open(out, "wb").write(pad(hdr) + pad(kernel) + pad(ramdisk) + (opt("--trailing") or "").encode())
