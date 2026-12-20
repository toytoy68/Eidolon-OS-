#!/usr/bin/env python3
"""bootimg_fit.py — critère R4 (« l'image tient dans la partition ») — Claude, 20/12/2026.

Outil HORS LIGNE, lecture seule : il ne parle à aucun appareil et n'écrit aucun
fichier. Deux usages :

  inspect IMAGE
      Décode l'en-tête d'une image de démarrage Android v0 (« ANDROID! ») :
      tailles noyau/ramdisk/second, adresses, page, ligne de commande, taille
      totale alignée. Sert à examiner la recovery d'ORIGINE (extraite d'un
      firmware Samsung vérifié) avant toute décision.

  fit --pit-blocks N [--block-size 512] [--page-size 2048] --kernel K [--dtb D] --ramdisk R
      Calcule la taille alignée de NOTRE future image (en-tête + noyau [+ DTB
      accolé] + ramdisk, chacun arrondi à la page) et la compare à la taille de
      la partition lue dans la PIT. Codes : 0 = tient avec la marge demandée ;
      1 = ne tient pas (R4 : réduire la mire, ne pas changer de partition) ;
      2 = erreur d'usage ou d'entrée.

Limites : l'unité « Partition Block Count » de la PIT eMMC Samsung est supposée
de 512 octets (à CONFIRMER sur la sortie print-pit de l'exemplaire) ; le format
exact accepté par le bootloader P4 (v0, taille de page, DTB accolé au zImage)
est une hypothèse à confirmer sur la recovery d'origine avec `inspect`.
"""
import argparse, os, struct, sys

HDR = struct.Struct("<8s10I16s512s32s1024s")  # en-tête Android boot image v0 (1632 octets)


def pages(n, page):
    return (n + page - 1) // page


def inspect(path):
    with open(path, "rb") as f:
        raw = f.read(HDR.size)
        f.seek(0, os.SEEK_END)
        fsize = f.tell()
    if len(raw) < HDR.size or raw[:8] != b"ANDROID!":
        print("ÉCHEC : pas d'en-tête « ANDROID! » (image v0 attendue)")
        return 1
    (magic, ksz, kaddr, rsz, raddr, ssz, saddr, tags, page, hver, osver,
     name, cmdline, idb, extra) = HDR.unpack(raw)
    if page not in (2048, 4096, 8192, 16384):
        print("ÉCHEC : taille de page invraisemblable (%d)" % page)
        return 1
    total = page * (1 + pages(ksz, page) + pages(rsz, page) + pages(ssz, page))
    print("format          : Android boot image, header_version=%d" % hver)
    print("page            : %d" % page)
    print("noyau           : %d octets @ 0x%08x" % (ksz, kaddr))
    print("ramdisk         : %d octets @ 0x%08x" % (rsz, raddr))
    print("second          : %d octets @ 0x%08x" % (ssz, saddr))
    print("tags (ATAGs)    : 0x%08x" % tags)
    print("nom             : %r" % name.rstrip(b"\0").decode("latin-1"))
    print("cmdline         : %r" % (cmdline.rstrip(b"\0") + extra.rstrip(b"\0")).decode("latin-1"))
    print("taille alignée  : %d octets (fichier : %d)" % (total, fsize))
    print("base déduite    : 0x%08x (noyau - 0x8000, convention mkbootimg)" % (kaddr - 0x8000))
    if fsize < total:
        print("ÉCHEC : fichier plus court que l'en-tête ne l'annonce")
        return 1
    return 0


def fit(a):
    try:
        k = os.path.getsize(a.kernel)
        d = os.path.getsize(a.dtb) if a.dtb else 0
        r = os.path.getsize(a.ramdisk)
    except OSError as e:
        print("ERREUR : %s" % e)
        return 2
    if a.pit_blocks <= 0 or a.block_size <= 0:
        print("ERREUR : PIT invalide")
        return 2
    part = a.pit_blocks * a.block_size
    page = a.page_size
    total = page * (1 + pages(k + d, page) + pages(r, page))
    limit = int(part * (1 - a.margin))
    print("partition       : %d blocs × %d = %d octets (marge exigée %.0f %% → %d utilisables)"
          % (a.pit_blocks, a.block_size, part, a.margin * 100, limit))
    print("image prévue    : %d octets (en-tête %d + noyau%s %d + ramdisk %d, pages de %d)"
          % (total, page, "+DTB" if d else "", k + d, r, page))
    if total <= limit:
        print("OK : tient (reste %d octets)" % (limit - total))
        return 0
    print("NON : dépasse de %d octets → R4 : réduire la mire (pas d'autre partition)" % (total - limit))
    return 1


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("inspect"); i.add_argument("image")
    f = sub.add_parser("fit")
    f.add_argument("--pit-blocks", type=int, required=True)
    f.add_argument("--block-size", type=int, default=512)
    f.add_argument("--page-size", type=int, default=2048)
    f.add_argument("--margin", type=float, default=0.10, help="marge de sécurité (défaut 10 %%)")
    f.add_argument("--kernel", required=True); f.add_argument("--dtb"); f.add_argument("--ramdisk", required=True)
    a = ap.parse_args()
    try:
        return inspect(a.image) if a.cmd == "inspect" else fit(a)
    except OSError as e:
        print("ERREUR : %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
