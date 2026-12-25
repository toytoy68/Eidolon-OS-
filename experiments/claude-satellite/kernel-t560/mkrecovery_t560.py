#!/usr/bin/env python3
"""mkrecovery_t560.py — image RECOVERY RAM pour le SM-T560 « gtelwifi » — Claude, 25/12/2026.

Profil « sprd » attendu par kconfig_gate --profile sprd :
  - en-tête Android v0, page 2048, base 0, noyau +0x8000, ramdisk +0x01000000,
    seconde +0x00F00000 (taille 0), étiquettes +0x100, nom de carte vide ;
  - mot header_version = dt_size (en-tête CAF), puis dt.img « SPRD » après le ramdisk ;
  - une entrée par DTB gtelwifi rev* de NOTRE construction, /chosen/bootargs fixé à la
    ligne Eidolon (le chargeur choisit l'entrée de la carte ; la sonde a vu la rév. 000a) ;
  - pas de bloc SEANDROIDENFORCE ni de signature : le chargeur ne vérifie pas les
    signatures (denizkoekden/gtelwifi-mainline, README ; TWRP non signé démarré par sboot).
Valeurs recoupées avec buildkit/mkimage.py de denizkoekden/gtelwifi-mainline (tiré du
device tree LineageOS gtelwifi) et le boot.sh de la source verrouillée (page 2048, mêmes
décalages, carte « sc8830 » ; nous suivons le nom vide du stock relevé par mainline).
Champ id : SHA-1 façon mkbootimg (noyau, ramdisk, seconde, dt, chacun suivi de sa taille).
Déterministe ; n'écrit que le fichier de sortie (et SORTIE-dt.img). N'autorise aucun flash.
Usage : mkrecovery_t560.py ZIMAGE INITRAMFS "LIGNE" SORTIE DTB…"""
import hashlib, os, struct, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "kconfig"))
import sprd_dt  # noqa: E402

if len(sys.argv) < 6:
    sys.exit(__doc__.rsplit("Usage : ", 1)[1])
z, rd, cmd, out = sys.argv[1:5]
dtb_paths = sorted(sys.argv[5:])
PAGE, BASE = 2048, 0
if len(cmd) >= 512 or not cmd.isascii():
    sys.exit("ligne de commande invalide")
kernel, ramdisk = open(z, "rb").read(), open(rd, "rb").read()
dtbs = [sprd_dt.set_bootargs(open(p, "rb").read(), cmd, len(ramdisk)) for p in dtb_paths]
revs = [sprd_dt.sc_id(d)[1] for d in dtbs]
if len(set(revs)) != len(revs):
    sys.exit("révisions de carte en double : %s" % revs)
dt = sprd_dt.build_dtimg(dtbs, PAGE)
sha = hashlib.sha1()
for blob in (kernel, ramdisk, b"", dt):
    sha.update(blob); sha.update(struct.pack("<I", len(blob)))
hdr = b"ANDROID!" + struct.pack("<10I", len(kernel), BASE + 0x8000, len(ramdisk), BASE + 0x01000000,
                                0, BASE + 0x00F00000, BASE + 0x100, PAGE, len(dt), 0)
hdr += b"\0" * 16 + cmd.encode().ljust(512, b"\0") + sha.digest().ljust(32, b"\0") + b"\0" * 1024
pad = lambda b: b + b"\0" * ((-len(b)) % PAGE)
img = pad(hdr) + pad(kernel) + pad(ramdisk) + pad(dt)
open(out, "wb").write(img)
open(os.path.splitext(out)[0] + "-dt.img", "wb").write(dt)
print("%s : %d octets, sha256 %s ; dt.img %d octets, révisions %s"
      % (out, len(img), hashlib.sha256(img).hexdigest(), len(dt), revs))
