#!/usr/bin/env python3
"""Tests négatifs du contrôle R10 (Claude, 20/12/2026 ; cas 1-4 de la revue GPT
7893973211). Chaque variante d'une archive VALIDE doit être refusée avec le
code 1, par le contrôle strict ; l'archive valide doit être acceptée.
Usage : test_r10.py ARCHIVE_VALIDE NOM=SHA256 NOM=SHA256 NOM=SHA256"""
import gzip, hashlib, io, os, stat, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkinitramfs as m

src = sys.argv[1]
shas = m.parse_shas(sys.argv[2:])
blob = open(src, "rb").read()
raw = gzip.decompress(blob)
TR = m.entry("TRAILER!!!", 0, ino=0)
assert raw.endswith(TR)
body = raw[:-len(TR)]
ents = m.check(src, shas)

def gz(b):
    o = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=o, mtime=0) as g:
        g.write(b)
    return o.getvalue()

def rebuild(mod=None, skip=None, extra=b""):
    out = b""
    for i, e in enumerate(ents, 1):
        if e["name"] == skip:
            continue
        d = dict(name=e["name"], mode=e["mode"], data=e["data"], rdev=e["rdev"], ino=i)
        if mod: mod(d)
        out += m.entry(d["name"], d["mode"], d["data"], rdev=d["rdev"], ino=d["ino"])
    return out + extra + TR

def patch_hdr(b, name, field, value):
    """modifie un champ (0..12) de l'en-tête de l'entrée « name »"""
    i = b.index(b"070701", b.index(b"070701"))
    while True:
        nsz = int(b[i + 6 + 88:i + 6 + 96], 16)
        if b[i + 110:i + 110 + nsz - 1] == name.encode():
            j = i + 6 + 8 * field
            return b[:j] + ("%08X" % value).encode() + b[j + 8:]
        i = b.index(b"070701", i + 110)

init_off = raw.index(b"init\0")
fake_elf = b"\x7fELF" + b"\0" * 60
cases = [
    # --- revue GPT ---
    ("GPT1 : deux entrées init (la seconde non ELF)",
     gz(body + m.entry("init", stat.S_IFREG | 0o755, b"NOT_ELF", ino=70) + TR)),
    ("GPT2 : bin/sh après une première bande-annonce",
     gz(raw + m.entry("bin/sh", stat.S_IFREG | 0o755, b"TEST", ino=80) + TR)),
    ("GPT3 : ELF en 0777", gz(rebuild(lambda d: d.update(mode=stat.S_IFREG | 0o777) if d["name"] == "bin/sat-demo" else None))),
    ("GPT4 : NUL terminal de « init » remplacé", gz(raw[:init_off + 4] + b"X" + raw[init_off + 5:])),
    # --- compléments ---
    ("ajout de /bin/sh", gz(body + m.entry("bin/sh", stat.S_IFREG | 0o755, fake_elf, ino=50) + TR)),
    ("nœud bloc /dev/mmcblk0", gz(body + m.entry("dev/mmcblk0", stat.S_IFBLK | 0o600, rdev=(179, 0), ino=51) + TR)),
    ("nœud caractère /dev/mem", gz(body + m.entry("dev/mem", stat.S_IFCHR | 0o600, rdev=(1, 1), ino=52) + TR)),
    ("entrée manquante", gz(rebuild(skip="bin/sat-probe"))),
    ("console 1:1 au lieu de 5:1", gz(rebuild(lambda d: d.update(rdev=(1, 1)) if d["name"] == "dev/console" else None))),
    ("ELF valide mais différent (empreinte)", gz(rebuild(lambda d: d.update(data=d["data"] + b"\0") if d["name"] == "bin/sat-probe" else None))),
    ("ordre modifié", gz(m.entry("bin", stat.S_IFDIR | 0o755, ino=1) + body[len(m.entry(".", stat.S_IFDIR | 0o755, ino=1)):] + TR)),
    ("uid non nul", gz(patch_hdr(raw, "init", 2, 1000))),
    ("mtime non nul", gz(patch_hdr(raw, "init", 5, 1))),
    ("nlink 2", gz(patch_hdr(raw, "bin", 4, 2))),
    ("contenu dans un répertoire", gz(rebuild(lambda d: d.update(data=b"abcd") if d["name"] == "proc" else None))),
    ("remplissage non nul", gz(raw[:init_off + 5] + b"\x01" + raw[init_off + 6:]) if raw[init_off + 5:init_off + 6] == b"\0" else None),
    ("données au-delà de la fin (taille gonflée)", gz(patch_hdr(raw, "bin/sat-demo", 6, len(raw)))),
    ("octets après la bande-annonce", gz(raw + b"\0" * 512)),
    ("second membre gzip concaténé", blob + gz(m.entry("bin/sh", stat.S_IFREG | 0o755, fake_elf, ino=9) + TR)),
    ("déchets après le gzip", blob + b"EIDOLON"),
    ("gzip avec nom de fichier (FNAME)", blob[:3] + b"\x08" + blob[4:10] + b"x\0" + blob[10:]),
    ("gzip tronqué", blob[:-9]),
    ("en-tête hex minuscule", gz(raw.replace(b"000041ED", b"000041ed", 1))),
]
fails = 0
for desc, data in cases:
    if data is None:
        print("SKIP inapplicable :", desc); continue
    with tempfile.NamedTemporaryFile(suffix=".cpio.gz") as t:
        t.write(data); t.flush()
        try:
            m.check(t.name, shas); print("FAIL non détecté :", desc); fails += 1
        except SystemExit as e:
            if e.code == 1: print("PASS refusé :", desc)
            else: print("FAIL code", e.code, desc); fails += 1
# extraction : aucune écriture si l'archive est refusée
with tempfile.TemporaryDirectory() as d, tempfile.NamedTemporaryFile(suffix=".cpio.gz") as t:
    t.write(cases[1][1]); t.flush(); dest = os.path.join(d, "x")
    try: m.extract(t.name, dest, shas); print("FAIL extraction d'une archive refusée"); fails += 1
    except SystemExit:
        if os.path.exists(dest): print("FAIL extraction partielle"); fails += 1
        else: print("PASS extraction refusée sans écriture")
n = sum(1 for _, d in cases if d is not None) + 1
print("RÉSUMÉ R10 négatifs : %d/%d" % (n - fails, n))
sys.exit(1 if fails else 0)
