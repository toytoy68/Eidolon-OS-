#!/usr/bin/env python3
"""bootimg_fit.py — critère R4 (« l'image tient dans la partition ») — Claude, 20/12/2026, v2.

v2 après la troisième revue GPT (PR #3) : marge bornée, page validée, fichiers
réguliers non vides, version d'en-tête refusée au lieu d'être interprétée,
unité PIT obligatoire, vérification de l'image RÉELLEMENT produite.

Outil HORS LIGNE, lecture seule. Ce n'est en aucun cas une autorisation de flash.

  inspect IMAGE
      Décode une image de démarrage Android **v0 uniquement** (« ANDROID! »,
      champ header_version = 0). Toute autre valeur → refus (code 1), sans
      interprétation. Signale les octets en surplus après la fin alignée
      (signatures ou « trailers » constructeur éventuels).

  fit --pit-blocks N --block-size B (--page-size P | --like IMAGE_ORIGINE)
      (--kernel K [--dtb D] --ramdisk R | --image IMAGE_PRODUITE) [--margin M]
      Avec --kernel/--ramdisk : ESTIMATION de la taille alignée.
      Avec --image : taille RÉELLE de l'image produite (décodée en v0, cohérence
      vérifiée) + SHA-256 imprimé. Seul ce mode sert à une recette R4.
      --block-size est obligatoire : aucune valeur par défaut (l'unité de la PIT
      doit être confirmée sur l'exemplaire). --like reprend la page de la
      recovery d'origine inspectée.

Codes : 0 tient / image valide ; 1 ne tient pas / image refusée ; 2 erreur
d'usage ou d'entrée.
"""
import argparse, hashlib, math, os, stat, struct, sys

HDR = struct.Struct("<8s10I16s512s32s1024s")  # en-tête v0 : 1632 octets
VALID_PAGES = (2048, 4096, 8192, 16384)


class InputError(Exception):
    pass


def pages(n, page):
    return (n + page - 1) // page


def regular_size(path, what, allow_empty=False):
    try:
        st = os.stat(path)
    except OSError as e:
        raise InputError("%s : %s" % (what, e.strerror))
    if not stat.S_ISREG(st.st_mode):
        raise InputError("%s : pas un fichier régulier (%s)" % (what, path))
    if st.st_size == 0 and not allow_empty:
        raise InputError("%s : fichier vide (%s)" % (what, path))
    return st.st_size


def decode(path):
    """Retourne un dict décrivant l'image v0, ou lève InputError avec la raison du refus."""
    fsize = regular_size(path, "image")
    with open(path, "rb") as f:
        raw = f.read(HDR.size)
    if len(raw) < HDR.size:
        raise InputError("fichier plus court qu'un en-tête v0 (%d < %d octets)" % (len(raw), HDR.size))
    (magic, ksz, kaddr, rsz, raddr, ssz, saddr, tags, page, hver, osver,
     name, cmdline, idb, extra) = HDR.unpack(raw)
    if magic != b"ANDROID!":
        raise InputError("pas d'en-tête « ANDROID! »")
    if hver != 0:
        raise InputError("header_version=%d non pris en charge (v0 seulement ; ne pas interpréter)" % hver)
    if page not in VALID_PAGES:
        raise InputError("taille de page %d non prise en charge (%s)" % (page, VALID_PAGES))
    if ksz == 0:
        raise InputError("noyau de taille nulle")
    if rsz == 0:
        raise InputError("ramdisk de taille nulle")
    total = page * (1 + pages(ksz, page) + pages(rsz, page) + pages(ssz, page))
    if fsize < total:
        raise InputError("image tronquée : %d octets pour %d annoncés" % (fsize, total))
    return dict(page=page, ksz=ksz, kaddr=kaddr, rsz=rsz, raddr=raddr, ssz=ssz, saddr=saddr,
                tags=tags, osver=osver, name=name.rstrip(b"\0").decode("latin-1"),
                cmdline=(cmdline.rstrip(b"\0") + extra.rstrip(b"\0")).decode("latin-1"),
                total=total, fsize=fsize)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for c in iter(lambda: f.read(1 << 16), b""):
            h.update(c)
    return h.hexdigest()


def cmd_inspect(a):
    try:
        d = decode(a.image)
    except InputError as e:
        print("REFUS : %s" % e)
        return 1
    print("format          : Android boot image v0")
    print("page            : %d" % d["page"])
    print("noyau           : %d octets @ 0x%08x" % (d["ksz"], d["kaddr"]))
    print("ramdisk         : %d octets @ 0x%08x" % (d["rsz"], d["raddr"]))
    print("second          : %d octets @ 0x%08x" % (d["ssz"], d["saddr"]))
    print("tags (ATAGs)    : 0x%08x" % d["tags"])
    print("os_version      : 0x%08x" % d["osver"])
    print("nom             : %r" % d["name"])
    print("cmdline         : %r" % d["cmdline"])
    print("taille alignée  : %d octets ; fichier : %d" % (d["total"], d["fsize"]))
    if d["fsize"] > d["total"]:
        print("surplus         : %d octets après la fin alignée (trailer/signature constructeur ?) "
              "— à conserver tel quel dans toute copie" % (d["fsize"] - d["total"]))
    print("base déduite    : 0x%08x (noyau - 0x8000, convention mkbootimg)" % (d["kaddr"] - 0x8000))
    print("sha256          : %s" % sha256(a.image))
    return 0


def cmd_fit(a):
    if not (isinstance(a.margin, float) and math.isfinite(a.margin) and 0.0 <= a.margin < 1.0):
        raise InputError("marge %r hors de [0, 1)" % a.margin)
    if a.pit_blocks <= 0:
        raise InputError("--pit-blocks doit être > 0")
    if a.block_size not in (512, 4096):
        raise InputError("--block-size %d inattendu (512 ou 4096, lu sur la PIT de l'exemplaire)" % a.block_size)
    if (a.page_size is None) == (a.like is None):
        raise InputError("donner exactement l'un de --page-size ou --like")
    if a.like:
        page = decode(a.like)["page"]
        print("page            : %d (reprise de la recovery d'origine %s)" % (page, a.like))
    else:
        page = a.page_size
        if page not in VALID_PAGES:
            raise InputError("--page-size %d non pris en charge %s" % (page, VALID_PAGES))
    part = a.pit_blocks * a.block_size
    limit = int(part * (1.0 - a.margin))
    print("partition       : %d blocs × %d = %d octets (marge %.1f %% → %d utilisables)"
          % (a.pit_blocks, a.block_size, part, a.margin * 100, limit))
    if a.image:
        if a.kernel or a.ramdisk or a.dtb:
            raise InputError("--image exclut --kernel/--ramdisk/--dtb")
        d = decode(a.image)
        if d["page"] != page:
            raise InputError("page de l'image (%d) ≠ page attendue (%d)" % (d["page"], page))
        size = d["fsize"]
        print("image produite  : %d octets réels (alignée %d), sha256 %s" % (size, d["total"], sha256(a.image)))
        kind = "RÉEL"
    else:
        if not (a.kernel and a.ramdisk):
            raise InputError("--kernel et --ramdisk requis (ou --image)")
        k = regular_size(a.kernel, "noyau")
        dt = regular_size(a.dtb, "dtb") if a.dtb else 0
        r = regular_size(a.ramdisk, "ramdisk")
        size = page * (1 + pages(k + dt, page) + pages(r, page))
        print("image estimée   : %d octets (en-tête %d + noyau%s %d + ramdisk %d)"
              % (size, page, "+DTB" if dt else "", k + dt, r))
        kind = "ESTIMATION"
    if size <= limit:
        print("OK (%s) : tient, reste %d octets. Ce n'est pas une autorisation de flash." % (kind, limit - size))
        return 0
    print("NON (%s) : dépasse de %d octets → R4 : réduire la mire, aucune autre partition" % (kind, size - limit))
    return 1


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("inspect"); i.add_argument("image")
    f = sub.add_parser("fit")
    f.add_argument("--pit-blocks", type=int, required=True)
    f.add_argument("--block-size", type=int, required=True)
    f.add_argument("--page-size", type=int)
    f.add_argument("--like", metavar="IMAGE_ORIGINE")
    f.add_argument("--margin", type=float, default=0.10)
    f.add_argument("--kernel"); f.add_argument("--dtb"); f.add_argument("--ramdisk")
    f.add_argument("--image", metavar="IMAGE_PRODUITE")
    a = ap.parse_args()
    try:
        return cmd_inspect(a) if a.cmd == "inspect" else cmd_fit(a)
    except InputError as e:
        print("ERREUR : %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
