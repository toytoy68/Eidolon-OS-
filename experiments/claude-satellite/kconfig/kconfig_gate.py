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
5. --bootimg : vérifie l'image RÉELLEMENT construite, profil v0 MINIMAL
   (revue GPT 7894791269) : en-tête canonique sans seconde charge, champs texte
   remplis de zéros après NUL, extra_cmdline vide, longueur exacte et
   remplissages nuls ; noyau = zImage ARM identifié dont la taille déclarée
   égale le segment (DTB ajouté, signature, bas de page = STOP), d'empreinte
   --zimage-sha256 (construction relue) ; config cherchée UNIQUEMENT dans
   l'unique flux gzip décompressé du zImage, un seul IKCONFIG, identique au
   --config ; ramdisk = --initramfs-sha256 ; ligne de l'en-tête = --cmdline.
   Un IKCONFIG peut être forgé : ceci ne démontre JAMAIS le code du noyau.
   Contrôle FINAL distinct : --bootimg-sha256 (manifeste relu), juste avant
   flash ; un code 0 de ce filtre n'autorise rien à lui seul.

Usage : kconfig_gate.py --config .config --cmdline "…" [--bootloader-extra "…"]
                        [--bootimg boot.img --initramfs-sha256 SHA --zimage-sha256 SHA
                         [--bootimg-sha256 SHA]]
Codes : 0 conforme ; 1 non conforme (STOP) ; 2 usage / fichier illisible."""
import argparse, gzip, hashlib, json, re, struct, sys, zlib

FORBIDDEN = [  # symbole exact ou préfixe suivi de « _ »
    "BLOCK", "MMC", "SDIO", "MTD", "NAND", "SCSI", "BLK_DEV", "ATA", "SATA", "USB_STORAGE", "MD", "UBI",
    "VIRTIO_BLK", "ZRAM", "NVMEM", "EEPROM", "I2C_CHARDEV", "SPI_SPIDEV", "UIO", "GPIO_SYSFS", "GPIO_CDEV",
    "DEBUG_FS", "DEVMEM", "DEVKMEM", "DEVPORT", "PROC_KCORE", "USB_GADGET", "USB_F_MASS_STORAGE",
    "USB_MASS_STORAGE", "ANDROID", "REGULATOR_USERSPACE_CONSUMER", "MODULES", "NET", "INET", "WLAN",
    "WIRELESS", "CFG80211", "BT", "SND", "SOUND", "MEDIA_SUPPORT", "VIDEO_DEV", "SWAP", "HIBERNATION",
    "KEXEC", "CMDLINE_FORCE", "CMDLINE_EXTEND",
]
ALLOWED_EXCEPT = ("ATAGS", "ATAGS_PROC", "MODULES_USE_ELF_REL", "BLK_DEV_INITRD", "MDIO", "NET_VENDOR")
# --allow-usb-acm (variante « -diag » de banc, SM-T560) : SEUL le gadget série ACM
# est toléré, pour lire le journal noyau depuis le Pi. Toute autre fonction gadget
# (stockage de masse, FunctionFS, Ethernet/RNDIS, composite Android, configfs…) reste
# interdite, et la liste exacte des symboles USB_* gadget activés est imposée.
USB_ACM_EXACT = {"USB_GADGET", "USB_GADGET_SPRD_DWC", "USB_SPRD_DWC", "USB_LIBCOMPOSITE", "USB_F_ACM",
                 "USB_U_SERIAL", "USB_F_SERIAL", "USB_F_OBEX", "USB_G_SERIAL"}
REQUIRED_Y = ["BLK_DEV_INITRD", "RD_GZIP", "DEVTMPFS", "PROC_FS", "SYSFS", "FB", "INPUT_EVDEV", "IKCONFIG", "KERNEL_GZIP"]
LINE = re.compile(r'^CONFIG_([A-Za-z0-9_]+)=(y|m|-?[0-9]+|0x[0-9a-fA-F]+|"(?:[^"\\]|\\.)*")$')
UNSET = re.compile(r"^# CONFIG_([A-Za-z0-9_]+) is not set$")
CMD_ALLOWED = {   # clé : motif complet de la valeur (None = drapeau sans valeur)
    "ro": None, "rdinit": r"/init", "console": r"(tty[01]|ttyS[0-3],115200n8)", "quiet": None,
    "loglevel": r"[0-7]", "panic": r"(0|10)",   # 10 : redémarrage 10 s après une panique (signal visible au banc)
    "sat.rotation": r"(0|90|180|270)", "sat.swap_xy": None,
    "sat.invert_x": None, "sat.invert_y": None, "sat.pressure_min": r"([0-9]|[1-9][0-9]|1[0-9][0-9]|2[0-4][0-9]|25[0-5])",
    "sat.demo_data": None, "sat.fbpan": None, "sat.diag": None, "sat.drm": None, "sat.power": None, "sat.backlight": r"[A-Za-z0-9_:-][A-Za-z0-9_:.-]{0,63}",
    # SM-T560, valeurs relevées dans le journal stock (non identifiantes) : tampon de
    # journal persistant Samsung (lisible ensuite par /proc/last_kmsg sous Android) et
    # panneau / logo, au cas où le chargeur ne fusionnerait pas sa ligne avec la nôtre
    "sec_log": r"0xffe00@0x86b00000", "lcd_id": r"ID[0-9A-F]{6}", "lcd_base": r"[0-9a-f]{8}", "sat.touch": r"event([0-9]|[12][0-9]|3[01])",
    "sat.fb": r"fb([0-9]|1[0-5])",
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


ZIMAGE_MAGIC = 0x016F2818


def ikconfig_from_kernel(kernel):
    """Revue GPT 7894791269, cas 4 : la configuration n'est cherchée QUE dans la
    charge décompressée du zImage identifié. Exigé : en-tête zImage ARM (magique
    à 0x24), taille déclarée = segment noyau (sinon DTB ajouté ou bourrage : STOP),
    aucun marqueur IKCFG en clair, UN SEUL flux gzip décompressible jusqu'à sa fin,
    et dedans exactement un couple IKCFG_ST…IKCFG_ED. Renvoie (config, motif)."""
    if len(kernel) < 0x30:
        return None, "noyau trop court pour un zImage"
    magic, start, end = struct.unpack_from("<III", kernel, 0x24)
    if magic != ZIMAGE_MAGIC:
        return None, "en-tête zImage ARM absent (magique 0x016F2818 à 0x24)"
    if start != 0 or end != len(kernel):
        return None, ("taille zImage déclarée %d ≠ segment noyau %d : DTB ajouté, signature ou bourrage — "
                      "format non qualifié, STOP" % (end - start, len(kernel)))
    if b"IKCFG_ST" in kernel or b"IKCFG_ED" in kernel:
        return None, "marqueur IKCONFIG en clair dans le zImage (configuration ambiguë)"
    streams = []
    off = kernel.find(b"\x1f\x8b\x08")
    while off >= 0:
        d = zlib.decompressobj(16 + 15)
        try:
            data = d.decompress(kernel[off:], 256 << 20)
            if d.eof and not d.unconsumed_tail:
                streams.append((off, data, len(kernel) - off - len(d.unused_data)))
        except zlib.error:
            pass
        off = kernel.find(b"\x1f\x8b\x08", off + 1)
    # un flux et ses éventuels faux départs internes : on garde les flux disjoints
    disjoint = []
    for o, data, n in streams:
        if not any(o2 <= o < o2 + n2 for o2, _, n2 in disjoint):
            disjoint.append((o, data, n))
    if len(disjoint) != 1:
        return None, "%d flux gzip complets dans le zImage (exactement 1 attendu)" % len(disjoint)
    img = disjoint[0][1]
    if img.count(b"IKCFG_ST") != 1 or img.count(b"IKCFG_ED") != 1:
        return None, "IKCONFIG absent ou multiple dans la charge décompressée"
    a, b = img.find(b"IKCFG_ST"), img.find(b"IKCFG_ED")
    if b < a:
        return None, "marqueurs IKCONFIG dans le désordre"
    try:
        return gzip.decompress(img[a + 8:b]), None
    except Exception:
        return None, "IKCONFIG non décompressible"


def zero(b):
    return not b.strip(b"\0")


def check_bootimg(path, cfg_raw, cmdline, ramdisk_sha, zimage_sha, bootimg_sha, profile="v0"):
    """Profil v0 MINIMAL (revue GPT 7894791269, cas 1 à 3) : en-tête canonique,
    pas de seconde charge, champs texte terminés et remplis de zéros,
    extra_cmdline vide, longueur exacte et remplissages nuls.
    Profil « sprd » (SM-T560, Spreadtrum) : identique, sauf que le mot d'en-tête
    header_version porte dt_size (en-tête CAF) et qu'un dt.img SPRD suit le ramdisk ;
    second_addr toléré à 0x00F00000 SEULEMENT si second_size = 0 ; dt.img contrôlé
    entrée par entrée (sprd_dt.check_dtimg : bootargs de chaque DTB = --cmdline)."""
    b = read(path); bad = []
    if len(b) < 1632 or b[:8] != b"ANDROID!":
        return ["boot.img : en-tête Android absent"], None
    ks, ka, rs, ra, ss, sa, ta, ps, hv, osv = struct.unpack_from("<10I", b, 8)
    dts = 0
    if profile == "sprd":
        dts, hv = hv, 0
        if not dts:
            bad.append("boot.img : profil sprd sans dt.img (dt_size nul)")
        if osv:
            bad.append("boot.img : mot suivant dt_size non nul (0x%x)" % osv)
        # adresses du profil (device tree LineageOS gtelwifi, base 0) ; le chargeur
        # sprd les ignore peut-être, mais toute autre valeur n'est pas qualifiée
        if (ka, ra, ta) != (0x8000, 0x01000000, 0x100):
            bad.append("boot.img : adresses noyau/ramdisk/étiquettes 0x%x/0x%x/0x%x ≠ profil sprd 0x8000/0x1000000/0x100" % (ka, ra, ta))
    elif hv != 0:
        bad.append("boot.img : version d'en-tête %d (seule la v0 est qualifiée)" % hv)
    if ps not in (2048, 4096) or not ks or not rs:
        return bad + ["boot.img : page %d / tailles noyau %d ramdisk %d invalides" % (ps, ks, rs)], None
    if ss or (sa and not (profile == "sprd" and sa == 0x00F00000)):
        bad.append("boot.img : seconde charge déclarée (second_size %d, second_addr 0x%x) — refusée" % (ss, sa))
    name, cmdf, extra = b[48:64], b[64:576], b[608:1632]
    for label, f in (("name", name), ("cmdline", cmdf)):
        z = f.find(b"\0")
        if z < 0 or not zero(f[z:]):
            bad.append("boot.img : champ %s non terminé par des zéros (données cachées après NUL)" % label)
    if not zero(extra):
        bad.append("boot.img : extra_cmdline non vide (%r…) — refusé pour le profil minimal" % extra.rstrip(b"\0")[:40])
    if not zero(b[1632:ps]):
        bad.append("boot.img : remplissage de l'en-tête non nul")
    pages = lambda n: (n + ps - 1) // ps
    k_off = ps; r_off = k_off + pages(ks) * ps; d_off = r_off + pages(rs) * ps; end = d_off + pages(dts) * ps
    if len(b) != end:
        bad.append("boot.img : longueur %d ≠ %d attendue (octets en trop ou image tronquée)" % (len(b), end))
    if end > len(b):
        return bad, None
    kernel, ramdisk = b[k_off:k_off + ks], b[r_off:r_off + rs]
    dt = b[d_off:d_off + dts]
    if not zero(b[k_off + ks:r_off]) or not zero(b[r_off + rs:d_off]) or not zero(b[d_off + dts:end]):
        bad.append("boot.img : remplissage non nul après le noyau ou le ramdisk")
    hcmd = cmdf.split(b"\0", 1)[0].decode("ascii", "replace")
    if hcmd != cmdline:
        bad.append("boot.img : ligne de commande de l'en-tête « %s » ≠ --cmdline" % hcmd)
    sha = lambda x: hashlib.sha256(x).hexdigest()
    if sha(ramdisk) != ramdisk_sha:
        bad.append("boot.img : ramdisk ≠ initramfs validé R10 (empreinte)")
    if sha(kernel) != zimage_sha:
        bad.append("boot.img : noyau ≠ zImage de la construction relue (empreinte)")
    if bootimg_sha and sha(b) != bootimg_sha:
        bad.append("boot.img : empreinte ≠ celle du manifeste (contrôle final avant flash)")
    dtinfo = {}
    if profile == "sprd":
        sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__))); import sprd_dt
        db, dtinfo = sprd_dt.check_dtimg(dt, cmdline, ps, rs)
        bad += ["boot.img : " + x for x in db]
        dtinfo = dict(dtinfo or {}, dt_sha256=sha(dt), dt_size=dts)
    emb, why = ikconfig_from_kernel(kernel)
    if emb is None:
        bad.append("boot.img : " + why)
    else:
        src = gzip.decompress(cfg_raw) if cfg_raw[:2] == b"\x1f\x8b" else cfg_raw
        if emb != src:
            bad.append("boot.img : configuration embarquée ≠ --config (le noyau flashé n'est pas celui contrôlé)")
    man = {"bootimg_sha256": sha(b), "zimage_sha256": sha(kernel), "ramdisk_sha256": sha(ramdisk),
           "config_sha256": sha(gzip.decompress(cfg_raw) if cfg_raw[:2] == b"\x1f\x8b" else cfg_raw), "cmdline": hcmd,
           "page_size": ps, "header_version": hv, "profile": profile}
    man.update(dtinfo)
    return bad, man


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", required=True)
    ap.add_argument("--cmdline", required=True)
    ap.add_argument("--bootloader-extra", default="", help="paramètres ajoutés par le chargeur (/proc/cmdline effective)")
    ap.add_argument("--bootimg")
    ap.add_argument("--initramfs-sha256")
    ap.add_argument("--zimage-sha256", help="empreinte du zImage produit par la construction relue")
    ap.add_argument("--bootimg-sha256", help="contrôle FINAL : empreinte attendue de boot.img (manifeste)")
    ap.add_argument("--allow-usb-acm", action="store_true",
                    help="variante -diag : tolère le seul gadget série ACM (journal vers le Pi)")
    ap.add_argument("--profile", choices=("v0", "sprd"), default="v0",
                    help="v0 minimal (N5110…) ou sprd : v0 + dt.img SPRD (SM-T560)")
    a = ap.parse_args()
    if bool(a.bootimg) != bool(a.initramfs_sha256) or bool(a.bootimg) != bool(a.zimage_sha256) or (a.bootimg_sha256 and not a.bootimg):
        print("--bootimg exige --initramfs-sha256 et --zimage-sha256 (--bootimg-sha256 en contrôle final)"); sys.exit(2)
    cfg_raw = read(a.config)
    on, bad, _ = parse_config(cfg_raw)
    for s, v in sorted(on.items()):
        # SCSI_MOD : symbole d'aide sans code (« default y if SCSI=n », noyaux 3.x) ;
        # toléré UNIQUEMENT si SCSI lui-même est désactivé
        if s == "SCSI_MOD" and on.get("SCSI") not in ("y", "m"):
            continue
        if a.allow_usb_acm and s in USB_ACM_EXACT:
            if v != "y":
                bad.append("CONFIG_%s=%s : gadget ACM intégré (=y) seulement" % (s, v))
            continue
        if v in ("y", "m") and forbidden(s):
            bad.append("CONFIG_%s=%s interdit" % (s, v))
    for s in REQUIRED_Y:
        if on.get(s) != "y":
            bad.append("CONFIG_%s=y exigé (%s)" % (s, on.get(s, "absent")))
    if on.get("INITRAMFS_SOURCE", '""') != '""':
        bad.append("CONFIG_INITRAMFS_SOURCE=%s : archive intégrée hors contrôle R10 (doit être vide)" % on["INITRAMFS_SOURCE"])
    if a.allow_usb_acm:
        gad = {s for s, v in on.items() if v in ("y", "m") and (s.startswith("USB_G_") or s.startswith("USB_F_")
               or "GADGET" in s or s in USB_ACM_EXACT or s in ("USB_U_ETHER", "USB_CONFIGFS", "USB_DWC_OTG"))}
        if gad != USB_ACM_EXACT:
            bad.append("--allow-usb-acm : gadgets activés %s ≠ ensemble ACM exact (manquants %s)"
                       % (sorted(gad - USB_ACM_EXACT), sorted(USB_ACM_EXACT - gad)))
    cb, count = check_cmdline(a.cmdline, CMD_ALLOWED, "ligne de l'image")
    bad += cb
    for k in ("ro", "rdinit"):
        if count.get(k) != 1:
            bad.append("ligne de l'image : « %s » exact obligatoire" % ("ro" if k == "ro" else "rdinit=/init"))
    if a.bootloader_extra:
        eb, _ = check_cmdline(a.bootloader_extra, BOOTLOADER_ALLOWED, "ajout du chargeur")
        bad += eb
    man = None
    if a.bootimg:
        for v in (a.initramfs_sha256, a.zimage_sha256) + ((a.bootimg_sha256,) if a.bootimg_sha256 else ()):
            if not re.fullmatch(r"[0-9a-f]{64}", v):
                print("empreinte invalide : %s" % v); sys.exit(2)
        bb, man = check_bootimg(a.bootimg, cfg_raw, a.cmdline, a.initramfs_sha256, a.zimage_sha256, a.bootimg_sha256, a.profile)
        bad += bb
    if a.profile != "v0" and not a.bootimg:
        print("--profile sprd n'a de sens qu'avec --bootimg"); sys.exit(2)
    if bad:
        stop(bad)
    if man:
        print("MANIFESTE " + json.dumps(man, sort_keys=True))
    print("pré-filtre OK : %d options canoniques, aucun symbole interdit, ligne « %s »%s"
          % (len(on), a.cmdline, " ; boot.img : profil %s, config embarquée, zImage, ramdisk et ligne identiques" % ("v0 minimal" if a.profile == "v0" else "sprd (v0 + dt.img contrôlé)") if a.bootimg else ""))
    print("RAPPEL : pré-filtre seulement — pas une preuve du code du noyau constructeur ; un IKCONFIG peut être forgé")
    if a.bootimg and not a.bootimg_sha256:
        print("NON FINAL : relancer avec --bootimg-sha256 (manifeste relu) juste avant flash ; un code 0 n'autorise rien seul")


if __name__ == "__main__":
    main()
