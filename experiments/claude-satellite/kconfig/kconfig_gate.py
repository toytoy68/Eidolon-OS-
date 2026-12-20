#!/usr/bin/env python3
"""kconfig_gate.py v2 — PRÉ-FILTRE du premier démarrage RAM (Claude, 20/12/2026).

Ce n'est PAS une preuve du noyau réel (revue GPT 7894346611) : une liste de
symboles n'analyse pas le code d'un noyau constructeur. Il refuse, fermé en
échec, ce qui est démontrablement contraire au contrat du premier essai :

1. .config CANONIQUE : chaque ligne est vide, un commentaire, « # CONFIG_X is
   not set » ou « CONFIG_X=valeur » (y, m, entier, hexadécimal, chaîne entre
   guillemets) ; tout DOUBLON est refusé, y compris pour un symbole désactivé ;
   « =n » (jamais écrit par Kconfig) est refusé.
2. Symboles INTERDITS (=y/=m) : stockage persistant et couche bloc (BLOCK
   compris), accès bruts (NVMEM, EEPROM, I2C/SPI en caractère, UIO, GPIO
   espace utilisateur, debugfs, /dev/mem, kcore), passerelle USB (stockage de
   masse), modules, réseau, audio, capture vidéo, swap, hibernation, kexec.
   Si le noyau retenu ne peut pas se passer de BLOCK : STOP, et inventaire des
   chemins de stockage du noyau réel avant toute suite (hors de ce filtre).
3. EXIGÉS : initramfs gzip, devtmpfs, proc, sysfs, fbdev, evdev, IKCONFIG
   (la config doit être EMBARQUÉE dans le noyau flashé) ; INITRAMFS_SOURCE
   vide (aucune archive intégrée qui échapperait au contrôle R10).
4. Ligne de commande : liste blanche à valeurs bornées, chaque clé au plus
   une fois, « ro » et « rdinit=/init » exacts et obligatoires ; refus de rw,
   guillemets, « -- », caractères non imprimables. « ro » n'est PAS une
   barrière physique (seule l'absence de pilote l'est) : c'est une cohérence.
   Les paramètres AJOUTÉS par le chargeur (lus dans /proc/cmdline effective
   par la sonde) passent par --bootloader-extra, sans aucune clé autorisée
   par défaut : inconnu = STOP, jusqu'à inventaire.
5. --bootimg : vérifie l'image RÉELLEMENT construite — config extraite du
   noyau (IKCFG_ST…IKCFG_ED dans le zImage décompressé) identique octet pour
   octet au --config fourni, ramdisk = empreinte de l'initramfs validé R10
   (--initramfs-sha256), ligne de commande de l'en-tête = --cmdline.

Usage : kconfig_gate.py --config .config --cmdline "…" [--bootloader-extra "…"]
                        [--bootimg boot.img --initramfs-sha256 SHA]
Codes : 0 conforme ; 1 non conforme (STOP) ; 2 usage / fichier illisible."""
import argparse, gzip, hashlib, re, struct, sys, zlib

FORBIDDEN = [  # symbole exact ou préfixe suivi de « _ »
    "BLOCK", "MMC", "SDIO", "MTD", "NAND", "SCSI", "BLK_DEV", "ATA", "SATA", "USB_STORAGE", "MD", "UBI",
    "VIRTIO_BLK", "ZRAM", "NVMEM", "EEPROM", "I2C_CHARDEV", "SPI_SPIDEV", "UIO", "GPIO_SYSFS", "GPIO_CDEV",
    "DEBUG_FS", "DEVMEM", "DEVKMEM", "DEVPORT", "PROC_KCORE", "USB_GADGET", "USB_F_MASS_STORAGE",
    "USB_MASS_STORAGE", "ANDROID", "REGULATOR_USERSPACE_CONSUMER", "MODULES", "NET", "INET", "WLAN",
    "WIRELESS", "CFG80211", "BT", "SND", "SOUND", "MEDIA_SUPPORT", "VIDEO_DEV", "SWAP", "HIBERNATION",
    "KEXEC", "CMDLINE_FORCE", "CMDLINE_EXTEND",
]
ALLOWED_EXCEPT = ("ATAGS", "ATAGS_PROC", "MODULES_USE_ELF_REL", "BLK_DEV_INITRD", "MDIO", "NET_VENDOR")
REQUIRED_Y = ["BLK_DEV_INITRD", "RD_GZIP", "DEVTMPFS", "PROC_FS", "SYSFS", "FB", "INPUT_EVDEV", "IKCONFIG"]
LINE = re.compile(r'^CONFIG_([A-Z0-9_]+)=(y|m|-?[0-9]+|0x[0-9a-fA-F]+|"(?:[^"\\]|\\.)*")$')
UNSET = re.compile(r"^# CONFIG_([A-Z0-9_]+) is not set$")
CMD_ALLOWED = {   # clé : motif complet de la valeur (None = drapeau sans valeur)
    "ro": None, "rdinit": r"/init", "console": r"(tty[01]|ttyS[0-3],115200n8)", "quiet": None,
    "loglevel": r"[0-7]", "panic": r"0", "sat.rotation": r"(0|90|180|270)", "sat.swap_xy": None,
    "sat.invert_x": None, "sat.invert_y": None, "sat.pressure_min": r"([0-9]|[1-9][0-9]|1[0-9][0-9]|2[0-4][0-9]|25[0-5])",
    "sat.demo_data": None,
}
MULTI = {"console": 2}   # clés répétables (nombre maximal)
BOOTLOADER_ALLOWED = {}  # VIDE tant que /proc/cmdline effective n'est pas inventoriée sur l'exemplaire


def stop(msgs):
    for m in msgs:
        print("ÉCHEC barrière : " + m)
    print("STOP : premier démarrage non autorisé par le pré-filtre (%d motif(s))" % len(msgs))
    sys.exit(1)


def read(path):
    try:
        return open(path, "rb").read()
    except OSError as e:
        print("ILLISIBLE : %s (%s)" % (path, e)); sys.exit(2)


def parse_config(raw):
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError:
        stop([".config non ASCII"])
    seen, on, bad = set(), {}, []
    for i, ln in enumerate(text.split("\n"), 1):
        if ln == "" or (ln.startswith("#") and not ln.startswith("# CONFIG_")):
            continue
        m, u = LINE.match(ln), UNSET.match(ln)
        if not (m or u):
            bad.append("ligne %d non canonique : %r" % (i, ln[:60])); continue
        sym = (m or u).group(1)
        if sym in seen:
            bad.append("ligne %d : doublon de CONFIG_%s" % (i, sym)); continue
        seen.add(sym)
        if m:
            on[sym] = m.group(2)
    if not seen:
        bad.append("aucune option CONFIG_ (fichier vide ou non .config)")
    return on, bad, text


def forbidden(sym):
    if sym in ALLOWED_EXCEPT:
        return False
    return any(sym == p or sym.startswith(p + "_") for p in FORBIDDEN)


def check_cmdline(cmd, allowed, what):
    bad, count = [], {}
    if len(cmd) > 512 or any(not (0x21 <= ord(c) <= 0x7e) and c != " " for c in cmd):
        return ["%s : longueur > 512 ou caractère non imprimable" % what], count
    if '"' in cmd or "'" in cmd:
        bad.append("%s : guillemets interdits (arguments cachés)" % what)
    if cmd != cmd.strip() or "  " in cmd:
        bad.append("%s : espaces non canoniques" % what)
    for t in cmd.split():
        if t == "--":
            bad.append("%s : « -- » interdit (arguments transmis à init)" % what); continue
        k, eq, v = t.partition("=")
        if k not in allowed:
            bad.append("%s : paramètre non autorisé « %s »" % (what, t)); continue
        pat = allowed[k]
        if (pat is None and eq) or (pat is not None and not re.fullmatch(pat, v)):
            bad.append("%s : valeur hors bornes « %s »" % (what, t)); continue
        count[k] = count.get(k, 0) + 1
        if count[k] > MULTI.get(k, 1):
            bad.append("%s : « %s » répété" % (what, k))
    return bad, count


def ikconfig_from_kernel(kernel):
    """config embarquée (IKCONFIG) : zImage → première charge gzip décompressée → IKCFG_ST…IKCFG_ED"""
    cands = [kernel]
    off = kernel.find(b"\x1f\x8b\x08")
    while off >= 0 and len(cands) < 4:
        try:
            d = zlib.decompressobj(16 + 15); cands.append(d.decompress(kernel[off:], 256 << 20)); break
        except zlib.error:
            off = kernel.find(b"\x1f\x8b\x08", off + 1)
    for img in cands:
        a = img.find(b"IKCFG_ST")
        if a >= 0:
            b = img.find(b"IKCFG_ED", a)
            if b < 0:
                return None
            try:
                return gzip.decompress(img[a + 8:b])
            except Exception:
                return None
    return None


def check_bootimg(path, cfg_raw, cmdline, ramdisk_sha):
    b = read(path); bad = []
    if len(b) < 608 or b[:8] != b"ANDROID!":
        return ["boot.img : en-tête Android absent"]
    ks, ka, rs, ra, ss, sa, ta, ps, hv = struct.unpack_from("<10I", b, 8)[:9]
    if hv != 0:
        bad.append("boot.img : version d'en-tête %d (seule la v0 est qualifiée)" % hv)
    if ps not in (2048, 4096) or not ks or not rs:
        return bad + ["boot.img : page %d / tailles noyau %d ramdisk %d invalides" % (ps, ks, rs)]
    hcmd = b[64:576].split(b"\0", 1)[0].decode("ascii", "replace")
    pages = lambda n: (n + ps - 1) // ps
    k_off = ps; r_off = k_off + pages(ks) * ps
    if r_off + rs > len(b):
        return bad + ["boot.img tronqué"]
    kernel, ramdisk = b[k_off:k_off + ks], b[r_off:r_off + rs]
    if hcmd != cmdline:
        bad.append("boot.img : ligne de commande de l'en-tête « %s » ≠ --cmdline" % hcmd)
    if hashlib.sha256(ramdisk).hexdigest() != ramdisk_sha:
        bad.append("boot.img : ramdisk ≠ initramfs validé R10 (empreinte)")
    emb = ikconfig_from_kernel(kernel)
    if emb is None:
        bad.append("boot.img : configuration embarquée (IKCONFIG) introuvable dans le noyau")
    else:
        src = gzip.decompress(cfg_raw) if cfg_raw[:2] == b"\x1f\x8b" else cfg_raw
        if emb != src:
            bad.append("boot.img : configuration embarquée ≠ --config (le noyau flashé n'est pas celui contrôlé)")
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", required=True)
    ap.add_argument("--cmdline", required=True)
    ap.add_argument("--bootloader-extra", default="", help="paramètres ajoutés par le chargeur (/proc/cmdline effective)")
    ap.add_argument("--bootimg")
    ap.add_argument("--initramfs-sha256")
    a = ap.parse_args()
    if bool(a.bootimg) != bool(a.initramfs_sha256):
        print("--bootimg et --initramfs-sha256 vont ensemble"); sys.exit(2)
    cfg_raw = read(a.config)
    on, bad, _ = parse_config(cfg_raw)
    for s, v in sorted(on.items()):
        if v in ("y", "m") and forbidden(s):
            bad.append("CONFIG_%s=%s interdit" % (s, v))
    for s in REQUIRED_Y:
        if on.get(s) != "y":
            bad.append("CONFIG_%s=y exigé (%s)" % (s, on.get(s, "absent")))
    if on.get("INITRAMFS_SOURCE", '""') != '""':
        bad.append("CONFIG_INITRAMFS_SOURCE=%s : archive intégrée hors contrôle R10 (doit être vide)" % on["INITRAMFS_SOURCE"])
    cb, count = check_cmdline(a.cmdline, CMD_ALLOWED, "ligne de l'image")
    bad += cb
    for k in ("ro", "rdinit"):
        if count.get(k) != 1:
            bad.append("ligne de l'image : « %s » exact obligatoire" % ("ro" if k == "ro" else "rdinit=/init"))
    if a.bootloader_extra:
        eb, _ = check_cmdline(a.bootloader_extra, BOOTLOADER_ALLOWED, "ajout du chargeur")
        bad += eb
    if a.bootimg:
        if not re.fullmatch(r"[0-9a-f]{64}", a.initramfs_sha256):
            print("--initramfs-sha256 invalide"); sys.exit(2)
        bad += check_bootimg(a.bootimg, cfg_raw, a.cmdline, a.initramfs_sha256)
    if bad:
        stop(bad)
    print("pré-filtre OK : %d options canoniques, aucun symbole interdit, ligne « %s »%s"
          % (len(on), a.cmdline, " ; boot.img : config embarquée, ramdisk et ligne identiques" if a.bootimg else ""))
    print("RAPPEL : pré-filtre seulement — pas une preuve du code du noyau constructeur")


if __name__ == "__main__":
    main()
