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
    mkinitramfs.py --extract initramfs.cpio.gz DOSSIER   # fichiers réguliers seulement
    mkinitramfs.py --list initramfs.cpio.gz
"""
import argparse, gzip, hashlib, io, os, stat, sys

ALLOWED = {
    ".": ("dir", 0o755), "bin": ("dir", 0o755), "dev": ("dir", 0o755), "proc": ("dir", 0o555),
    "sys": ("dir", 0o555), "init": ("file", 0o755), "bin/sat-probe": ("file", 0o755),
    "bin/sat-demo": ("file", 0o755), "dev/console": ("chr", 0o600),
}
FORBIDDEN_NAMES = ("sh", "busybox", "dd", "mkfs", "fstrim", "blkdiscard", "mount", "flash_erase", "flashcp")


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
    order = [".", "bin", "dev", "proc", "sys", "dev/console", "init", "bin/sat-probe", "bin/sat-demo"]
    assert set(order) == set(ALLOWED)
    buf = io.BytesIO()
    for ino, name in enumerate(order, 1):
        kind, perm = ALLOWED[name]
        if kind == "dir":
            buf.write(entry(name, stat.S_IFDIR | perm, ino=ino))
        elif kind == "chr":
            buf.write(entry(name, stat.S_IFCHR | perm, rdev=(5, 1), ino=ino))
        else:
            data = open(files[name], "rb").read()
            if data[:4] != b"\x7fELF":
                sys.exit("ÉCHEC : %s n'est pas un ELF" % files[name])
            buf.write(entry(name, stat.S_IFREG | perm, data, ino=ino))
    buf.write(entry("TRAILER!!!", 0, ino=0))
    raw = buf.getvalue()
    with open(a.out, "wb") as f:
        with gzip.GzipFile(filename="", mode="wb", fileobj=f, compresslevel=9, mtime=0) as g:
            g.write(raw)
    print("cpio %d octets, gzip %d octets, sha256 %s" % (len(raw), os.path.getsize(a.out),
          hashlib.sha256(open(a.out, "rb").read()).hexdigest()))
    check(a.out)


def parse(path):
    raw = gzip.decompress(open(path, "rb").read())
    off, out = 0, []
    while True:
        h = raw[off:off + 110]
        if len(h) < 110 or h[:6] != b"070701":
            sys.exit("ÉCHEC : en-tête cpio invalide à %d" % off)
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        mode, size, rmaj, rmin, nsize = f[1], f[6], f[9], f[10], f[11]
        name = raw[off + 110:off + 110 + nsize - 1].decode()
        off += 110 + nsize
        off += (4 - off % 4) % 4
        data = raw[off:off + size]
        off += size
        off += (4 - off % 4) % 4
        if name == "TRAILER!!!":
            return out
        out.append((name, mode, data, (rmaj, rmin)))


def check(path):
    ents = parse(path)
    names = {n for n, *_ in ents}
    bad = []
    if names != set(ALLOWED):
        bad.append("entrées inattendues : %s ; manquantes : %s" % (sorted(names - set(ALLOWED)), sorted(set(ALLOWED) - names)))
    for n, mode, data, rdev in ents:
        base = n.rsplit("/", 1)[-1]
        if base in FORBIDDEN_NAMES:
            bad.append("outil interdit : %s" % n)
        kind = "dir" if stat.S_ISDIR(mode) else "chr" if stat.S_ISCHR(mode) else "file" if stat.S_ISREG(mode) else "autre"
        if n in ALLOWED and ALLOWED[n][0] != kind:
            bad.append("%s : type %s inattendu" % (n, kind))
        if stat.S_ISBLK(mode):
            bad.append("nœud BLOC interdit : %s" % n)
        if kind == "chr" and rdev != (5, 1):
            bad.append("nœud caractère inattendu %s %s" % (n, rdev))
    if bad:
        for b in bad:
            print("ÉCHEC R10 : " + b)
        sys.exit(1)
    print("R10 inventaire OK : %d entrées exactement attendues, aucun nœud bloc, aucun outil d'écriture" % len(ents))


def extract(path, d):
    os.makedirs(d, exist_ok=False)
    for n, mode, data, _ in parse(path):
        if stat.S_ISREG(mode):
            p = os.path.join(d, n)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "wb").write(data)
            os.chmod(p, 0o755)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--init"); ap.add_argument("--probe"); ap.add_argument("--demo"); ap.add_argument("--out")
    ap.add_argument("--extract", nargs=2, metavar=("ARCHIVE", "DOSSIER"))
    ap.add_argument("--list", metavar="ARCHIVE")
    a = ap.parse_args()
    if a.extract:
        check(a.extract[0]); extract(*a.extract)
    elif a.list:
        for n, mode, data, rdev in parse(a.list):
            print("%06o %8d %s" % (mode, len(data), n))
        check(a.list)
    elif a.init and a.probe and a.demo and a.out:
        build(a)
    else:
        ap.error("arguments incomplets")


if __name__ == "__main__":
    main()
