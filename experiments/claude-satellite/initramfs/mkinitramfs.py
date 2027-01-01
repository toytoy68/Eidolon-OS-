#!/usr/bin/env python3
"""mkinitramfs.py — initramfs déterministe de la première image RAM (Claude, 20/12/2026).

Construit une archive cpio « newc » SANS droits root (les en-têtes sont écrits
directement, nœud /dev/console compris), horodatages à 0, propriétaire 0:0,
puis la compresse en gzip reproductible (-n). Contenu EXACT, rien d'autre :

    /init              sat-init (PID 1)
    /bin/sat-probe     sonde lecture seule
    /bin/sat-demo      moteur GPT + HAL
    /dev/console       nœud caractère 5:1 (console du noyau avant devtmpfs)
    /proc /sys /dev /bin  répertoires vides

Contrôle R10 (inventaire) : la liste des entrées est comparée à cette liste
blanche ; toute autre entrée fait échouer la construction. Pas de shell, pas
de BusyBox, aucun outil d'écriture ou d'effacement (dd, mkfs, fstrim,
blkdiscard, mount, flash_*). La qualification ISA est faite à part (isa_gate
sur l'arborescence extraite par --extract).

Usage :
    mkinitramfs.py --init INIT --probe PROBE --demo DEMO --out initramfs.cpio.gz
    mkinitramfs.py --extract initramfs.cpio.gz DOSSIER --sha init=… --sha bin/sat-probe=… --sha bin/sat-demo=…
    mkinitramfs.py --list initramfs.cpio.gz [--sha …]

Contrôle strict (revue GPT 7893973211) : un seul membre gzip sans rien après,
en-têtes hexadécimaux, noms terminés par un NUL unique, remplissage nul, rien
après la bande-annonce, liste ORDONNÉE exacte de 9 entrées uniques, mode,
uid/gid, nlink, mtime, ino, rdev exacts, aucun contenu pour les entrées non
régulières, et empreintes des trois ELF de la construction de confiance.
L'extraction n'écrit qu'après validation complète.
"""
import argparse, gzip, hashlib, io, os, stat, sys, zlib

# Inventaire EXACT, dans l'ordre : (nom, type, permissions, rdev)
SPEC = [(".", stat.S_IFDIR, 0o755, (0, 0)), ("bin", stat.S_IFDIR, 0o755, (0, 0)),
        ("dev", stat.S_IFDIR, 0o755, (0, 0)), ("proc", stat.S_IFDIR, 0o555, (0, 0)),
        ("sys", stat.S_IFDIR, 0o555, (0, 0)), ("dev/console", stat.S_IFCHR, 0o600, (5, 1)),
        ("init", stat.S_IFREG, 0o755, (0, 0)), ("bin/sat-probe", stat.S_IFREG, 0o755, (0, 0)),
        ("bin/sat-demo", stat.S_IFREG, 0o755, (0, 0))]
ELF_NAMES = ("init", "bin/sat-probe", "bin/sat-demo")
MAX_RAW = 64 << 20
FORBIDDEN_NAMES = ("sh", "busybox", "dd", "mkfs", "fstrim", "blkdiscard", "mount", "flash_erase", "flashcp")


def fail(msg):
    print("ÉCHEC R10 : " + msg)
    sys.exit(1)


def entry(name, mode, data=b"", rdev=(0, 0), ino=1):
    namez = name.encode() + b"\0"
    hdr = "070701" + "".join("%08X" % v for v in (
        ino, mode, 0, 0, 1, 0, len(data), 0, 0, rdev[0], rdev[1], len(namez), 0))
    out = hdr.encode() + namez
    out += b"\0" * ((4 - len(out) % 4) % 4)
    out += data
    out += b"\0" * ((4 - len(out) % 4) % 4)
    return out


def build(a):
    files = {"init": a.init, "bin/sat-probe": a.probe, "bin/sat-demo": a.demo}
    buf = io.BytesIO()
    shas = {}
    for ino, (name, typ, perm, rdev) in enumerate(SPEC, 1):
        data = b""
        if typ == stat.S_IFREG:
            data = open(files[name], "rb").read()
            if data[:4] != b"\x7fELF":
                sys.exit("ÉCHEC : %s n'est pas un ELF" % files[name])
            shas[name] = hashlib.sha256(data).hexdigest()
        buf.write(entry(name, typ | perm, data, rdev=rdev, ino=ino))
    buf.write(entry("TRAILER!!!", 0, ino=0))
    raw = buf.getvalue()
    with open(a.out, "wb") as f:
        with gzip.GzipFile(filename="", mode="wb", fileobj=f, compresslevel=9, mtime=0) as g:
            g.write(raw)
    print("cpio %d octets, gzip %d octets, sha256 %s" % (len(raw), os.path.getsize(a.out),
          hashlib.sha256(open(a.out, "rb").read()).hexdigest()))
    check(a.out, shas)


def gunzip_strict(blob):
    """Un seul membre gzip, sans nom/commentaire/extra, mtime 0, rien après."""
    if len(blob) < 18 or blob[:3] != b"\x1f\x8b\x08":
        fail("pas un gzip deflate")
    if blob[3] != 0:
        fail("drapeaux gzip 0x%02x (nom/commentaire/extra interdits)" % blob[3])
    if blob[4:8] != b"\0\0\0\0":
        fail("horodatage gzip non nul")
    d = zlib.decompressobj(16 + 15)
    try:
        raw = d.decompress(blob, MAX_RAW + 1)
    except zlib.error as e:
        fail("gzip corrompu : %s" % e)
    if len(raw) > MAX_RAW or d.unconsumed_tail:
        fail("archive décompressée trop grande")
    if not d.eof:
        fail("gzip tronqué")
    if d.unused_data:
        fail("%d octets après le membre gzip (membre concaténé ou ajout)" % len(d.unused_data))
    return raw


def parse(path):
    """Analyse STRICTE : en-têtes hex, nom terminé par un seul NUL, bornes,
    remplissage nul, rien après la bande-annonce. Renvoie les entrées brutes."""
    raw = gunzip_strict(open(path, "rb").read())
    off, out = 0, []
    def zpad(o):
        q = (4 - o % 4) % 4
        if o + q > len(raw):
            fail("remplissage hors limites à %d" % o)
        if raw[o:o + q] != b"\0" * q:
            fail("remplissage non nul à %d" % o)
        return o + q
    while True:
        h = raw[off:off + 110]
        if len(h) < 110 or h[:6] != b"070701":
            fail("en-tête cpio invalide à %d" % off)
        fx = h[6:]
        if any(c not in b"0123456789ABCDEF" for c in fx):
            fail("champ d'en-tête non hexadécimal à %d" % off)
        f = [int(fx[8 * i:8 * i + 8], 16) for i in range(13)]
        ino, mode, uid, gid, nlink, mtime, size, dmaj, dmin, rmaj, rmin, nsize, chk = f
        if nsize < 2 or off + 110 + nsize > len(raw):
            fail("taille de nom invalide à %d" % off)
        nb = raw[off + 110:off + 110 + nsize]
        if nb[-1:] != b"\0" or b"\0" in nb[:-1]:
            fail("nom non terminé par un NUL unique à %d" % off)
        try:
            name = nb[:-1].decode("ascii")
        except UnicodeDecodeError:
            fail("nom non ASCII à %d" % off)
        off = zpad(off + 110 + nsize)
        if off + size > len(raw):
            fail("données hors limites : %s" % name)
        data = raw[off:off + size]
        off = zpad(off + size)
        out.append(dict(name=name, ino=ino, mode=mode, uid=uid, gid=gid, nlink=nlink, mtime=mtime,
                        size=size, dev=(dmaj, dmin), rdev=(rmaj, rmin), chk=chk, data=data))
        if name == "TRAILER!!!":
            if off != len(raw):
                fail("%d octets après la bande-annonce" % (len(raw) - off))
            return out


def check(path, shas=None):
    """Inventaire R10 exact. shas : {nom: sha256} des ELF de la construction de
    confiance ; obligatoire pour extraire (un ELF renommé ne se reconnaît pas à
    son nom ni à son en-tête)."""
    ents = parse(path)
    tr = ents.pop()
    if (tr["ino"], tr["mode"], tr["uid"], tr["gid"], tr["nlink"], tr["mtime"], tr["size"], tr["dev"], tr["rdev"], tr["chk"]) \
            != (0, 0, 0, 0, 1, 0, 0, (0, 0), (0, 0), 0):
        fail("bande-annonce non canonique")
    names = [e["name"] for e in ents]
    for e in ents:
        if e["name"].rsplit("/", 1)[-1] in FORBIDDEN_NAMES:
            fail("outil interdit : %s" % e["name"])
        if stat.S_ISBLK(e["mode"]):
            fail("nœud BLOC interdit : %s" % e["name"])
    if len(ents) != len(SPEC) or len(set(names)) != len(names):
        fail("%d entrées (%d distinctes), %d exactement attendues" % (len(ents), len(set(names)), len(SPEC)))
    for i, (e, (name, typ, perm, rdev)) in enumerate(zip(ents, SPEC), 1):
        if e["name"] != name:
            fail("entrée %d : %r au lieu de %r (ordre et noms exacts)" % (i, e["name"], name))
        if e["mode"] != typ | perm:
            fail("%s : mode %06o au lieu de %06o" % (name, e["mode"], typ | perm))
        if (e["ino"], e["uid"], e["gid"], e["nlink"], e["mtime"], e["dev"], e["chk"]) != (i, 0, 0, 1, 0, (0, 0), 0):
            fail("%s : métadonnées non canoniques (ino/uid/gid/nlink/mtime/dev/check)" % name)
        if e["rdev"] != rdev:
            fail("%s : rdev %s au lieu de %s" % (name, e["rdev"], rdev))
        if typ != stat.S_IFREG:
            if e["size"]:
                fail("%s : contenu non vide pour une entrée non régulière" % name)
        else:
            if e["data"][:4] != b"\x7fELF":
                fail("%s : pas un ELF" % name)
            if shas is not None and hashlib.sha256(e["data"]).hexdigest() != shas.get(name):
                fail("%s : empreinte différente de la construction de confiance" % name)
    print("R10 inventaire OK : %d entrées exactement attendues%s, aucun nœud bloc, aucun outil d'écriture"
          % (len(ents), ", empreintes ELF vérifiées" if shas is not None else " (empreintes NON vérifiées)"))
    return ents


def extract(path, d, shas):
    ents = check(path, shas)          # validation COMPLÈTE avant toute écriture
    os.makedirs(d, exist_ok=False)
    for e in ents:
        if e["name"] in ELF_NAMES:
            p = os.path.join(d, e["name"])
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "xb") as f:
                f.write(e["data"])
            os.chmod(p, 0o755)


def parse_shas(items):
    shas = {}
    for it in items or []:
        n, _, h = it.partition("=")
        if n not in ELF_NAMES or len(h) != 64 or any(c not in "0123456789abcdef" for c in h) or n in shas:
            sys.exit("--sha invalide : %s" % it)
        shas[n] = h
    if items is not None and set(shas) != set(ELF_NAMES):
        sys.exit("--sha : les trois empreintes sont requises (%s)" % ", ".join(ELF_NAMES))
    return shas if items is not None else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--init"); ap.add_argument("--probe"); ap.add_argument("--demo"); ap.add_argument("--out")
    ap.add_argument("--extract", nargs=2, metavar=("ARCHIVE", "DOSSIER"))
    ap.add_argument("--list", metavar="ARCHIVE")
    ap.add_argument("--sha", action="append", metavar="NOM=SHA256", help="empreinte attendue d'un ELF (x3)")
    a = ap.parse_args()
    shas = parse_shas(a.sha)
    if a.extract:
        if shas is None:
            sys.exit("--extract exige --sha pour les trois ELF")
        extract(a.extract[0], a.extract[1], shas)
    elif a.list:
        for e in check(a.list, shas):
            print("%06o %8d %s %s" % (e["mode"], e["size"], e["name"],
                  hashlib.sha256(e["data"]).hexdigest() if e["size"] else ""))
    elif a.init and a.probe and a.demo and a.out:
        build(a)
    else:
        ap.error("arguments incomplets")


if __name__ == "__main__":
    main()
