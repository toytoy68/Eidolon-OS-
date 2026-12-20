#!/usr/bin/env python3
"""kconfig_gate.py — barrière finale du premier démarrage RAM (Claude, 20/12/2026).

Revue GPT 7893973211 : l'inventaire de l'initramfs et le code lu ne prouvent
pas « aucune écriture interne ». Ce contrôle, FERMÉ EN ÉCHEC, porte sur la
configuration EFFECTIVE du noyau (le .config produit par la construction, ou
/proc/config.gz extrait d'une image) et sur la ligne de commande de l'image :

  INTERDIT (=y ou =m) : tout pilote de stockage persistant (MMC/SD/SDHCI/Tegra,
  MTD/NAND, SCSI/ATA/USB-storage, blocs virtuels), modules chargeables, réseau,
  audio, capture vidéo/caméra, swap, hibernation/reprise.
  EXIGÉ (=y) : initramfs gzip, devtmpfs, proc, sysfs, framebuffer, evdev.
  Ligne de commande : aucun root=, resume=, init=, rdinit= autre que /init,
  aucun paramètre de stockage ou de réseau (mmc*, nfs*, ip=), « ro ».

Si un symbole interdit ne peut pas être retiré sur le matériel, la barrière
échoue : pas de premier démarrage (STOP), pas de contournement.
Usage : kconfig_gate.py --config .config --cmdline "…"
Codes : 0 conforme ; 1 non conforme ; 2 usage / fichier illisible."""
import argparse, gzip, re, sys

FORBIDDEN = [  # préfixes de symboles
    "MMC", "SDIO", "MMC_SDHCI", "MMC_BLOCK", "MTD", "NAND", "SCSI", "BLK_DEV_SD", "ATA", "SATA", "USB_STORAGE",
    "BLK_DEV_LOOP", "BLK_DEV_NBD", "BLK_DEV_RAM", "BLK_DEV_DM", "MD", "UBI", "VIRTIO_BLK", "ZRAM", "MODULES",
    "NET", "INET", "WLAN", "WIRELESS", "CFG80211", "BT", "SND", "SOUND", "MEDIA_SUPPORT", "VIDEO_DEV",
    "SWAP", "HIBERNATION", "PM_SLEEP_SMP_NONZERO_CPU", "KEXEC", "DEVMEM", "DEVKMEM", "DEVPORT",
]
ALLOWED_EXCEPT = {  # symboles commençant par un préfixe interdit mais sans accès au stockage ni réseau
    "NET_VENDOR", "MDIO", "ATAGS", "ATAGS_PROC", "MODULES_USE_ELF_REL", "NETFILTER_",
}
REQUIRED = ["BLK_DEV_INITRD", "RD_GZIP", "DEVTMPFS", "PROC_FS", "SYSFS", "FB", "INPUT_EVDEV"]
CMD_FORBIDDEN = re.compile(r"^(root|resume|nfsroot|ip|mtdparts|blkdevparts|init|noinitrd|rootwait|rootfstype|"
                           r"mmc[a-z0-9_.]*|sdhci[a-z0-9_.]*|tegra_sdhci[a-z0-9_.]*|swap[a-z0-9_.]*|initcall_blacklist)(=|$)")


def load(path):
    try:
        b = open(path, "rb").read()
        if b[:2] == b"\x1f\x8b":
            b = gzip.decompress(b)
        return b.decode("ascii")
    except Exception as e:
        print("ILLISIBLE : %s (%s)" % (path, e)); sys.exit(2)


def parse(text):
    on = {}
    for ln in text.splitlines():
        m = re.match(r"^CONFIG_([A-Z0-9_]+)=(y|m|.*)$", ln.strip())
        if m:
            on[m.group(1)] = m.group(2)
    if not on:
        print("ÉCHEC : aucune option CONFIG_ (fichier vide ou non .config)"); sys.exit(1)
    return on


def forbidden(sym):
    if any(sym == e or sym.startswith(e) for e in ALLOWED_EXCEPT):
        return False
    return any(sym == p or sym.startswith(p + "_") for p in FORBIDDEN)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", required=True)
    ap.add_argument("--cmdline", required=True)
    a = ap.parse_args()
    on = parse(load(a.config))
    bad = []
    for s, v in sorted(on.items()):
        if v in ("y", "m") and forbidden(s):
            bad.append("CONFIG_%s=%s interdit" % (s, v))
    for s in REQUIRED:
        if on.get(s) != "y":
            bad.append("CONFIG_%s=y exigé (%s)" % (s, on.get(s, "absent")))
    for k in ("CMDLINE_FORCE", "CMDLINE_EXTEND"):
        if on.get(k) == "y":
            bad.append("CONFIG_%s : la ligne de commande effective ne serait pas celle de l'image" % k)
    toks = a.cmdline.split()
    for t in toks:
        if t.startswith("rdinit=") and t != "rdinit=/init":
            bad.append("%s : seul rdinit=/init est accepté" % t)
        elif CMD_FORBIDDEN.match(t):
            bad.append("paramètre interdit : %s" % t)
    if "ro" not in toks:
        bad.append("« ro » absent de la ligne de commande")
    if bad:
        for b in bad:
            print("ÉCHEC barrière : " + b)
        print("STOP : premier démarrage non autorisé par la barrière (%d motif(s))" % len(bad))
        sys.exit(1)
    print("barrière OK : %d options, aucun pilote de stockage/réseau/audio/caméra/swap/modules, ligne « %s »"
          % (len(on), a.cmdline))


if __name__ == "__main__":
    main()
