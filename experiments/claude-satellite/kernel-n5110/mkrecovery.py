#!/usr/bin/env python3
"""mkrecovery.py — image RECOVERY RAM (Android boot v0) pour le GT-N5110 — Claude, 24/12/2026.

Profil v0 MINIMAL attendu par kconfig_gate --bootimg : pas de seconde charge
(second_size = second_addr = 0), extra_cmdline vide, champs remplis de zéros,
remplissages nuls, longueur exacte. Adresses issues de la configuration de
construction LineageOS (device/samsung/smdk4412-common, BoardCommonConfig.mk,
commit b4e87485…) : BOARD_KERNEL_BASE 0x40000000, page 2048, décalages par
défaut de mkbootimg (noyau +0x8000, ramdisk +0x01000000, étiquettes +0x100).
Champ id : SHA-1 de mkbootimg (noyau, taille, ramdisk, taille, seconde, taille).
Déterministe ; aucune écriture hors du fichier de sortie. N'autorise aucun flash.
Usage : mkrecovery.py ZIMAGE INITRAMFS "LIGNE" SORTIE"""
import hashlib, struct, sys

z, rd, cmd, out = sys.argv[1:5]
kernel, ramdisk = open(z, "rb").read(), open(rd, "rb").read()
BASE, PAGE = 0x40000000, 2048
if len(cmd) >= 512 or not cmd.isascii():
    sys.exit("ligne de commande invalide")
sha = hashlib.sha1()
for blob in (kernel, ramdisk, b""):
    sha.update(blob); sha.update(struct.pack("<I", len(blob)))
hdr = b"ANDROID!" + struct.pack("<10I", len(kernel), BASE + 0x8000, len(ramdisk), BASE + 0x01000000, 0, 0,
                                BASE + 0x100, PAGE, 0, 0)
hdr += b"eidolon-mire".ljust(16, b"\0") + cmd.encode().ljust(512, b"\0") + sha.digest().ljust(32, b"\0") + b"\0" * 1024
pad = lambda b: b + b"\0" * ((-len(b)) % PAGE)
img = pad(hdr) + pad(kernel) + pad(ramdisk)
open(out, "wb").write(img)
print("%s : %d octets, sha256 %s" % (out, len(img), hashlib.sha256(img).hexdigest()))
