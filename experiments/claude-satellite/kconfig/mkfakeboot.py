#!/usr/bin/env python3
"""boot.img v0 SYNTHÉTIQUE pour tester kconfig_gate --bootimg (aucun vrai noyau).
Usage : mkfakeboot.py CONFIG RAMDISK CMDLINE SORTIE [--no-ikconfig]"""
import gzip, struct, sys
cfg, rd, cmd, out = sys.argv[1:5]
ik = b"" if "--no-ikconfig" in sys.argv else b"IKCFG_ST" + gzip.compress(open(cfg, "rb").read(), mtime=0) + b"IKCFG_ED"
kernel = b"\x00" * 36 + b"ZIMAGE-SYNTHETIQUE" + gzip.compress(b"vmlinux synthetique " * 10 + ik + b"fin", mtime=0)
ramdisk = open(rd, "rb").read(); ps = 2048
hdr = b"ANDROID!" + struct.pack("<10I", len(kernel), 0x10008000, len(ramdisk), 0x11000000, 0, 0, 0x10000100, ps, 0, 0)
hdr += b"\0" * 16 + cmd.encode().ljust(512, b"\0") + b"\0" * 32 + b"\0" * 1024
pad = lambda b: b + b"\0" * ((-len(b)) % ps)
open(out, "wb").write(pad(hdr) + pad(kernel) + pad(ramdisk))
