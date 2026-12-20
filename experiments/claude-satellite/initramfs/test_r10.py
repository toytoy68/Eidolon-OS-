#!/usr/bin/env python3
"""Tests négatifs de l'inventaire R10 (Claude, 20/12/2026) : une archive valide
modifiée par ajout d'un shell, d'un nœud bloc, d'un nœud caractère inattendu ou
par suppression d'une entrée doit être refusée. Usage : test_r10.py ARCHIVE_VALIDE"""
import gzip, os, stat, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkinitramfs as m

src = sys.argv[1]
raw = gzip.decompress(open(src, "rb").read())
body = raw[:raw.rfind(b"070701")]
cases = [("ajout de /bin/sh", body + m.entry("bin/sh", stat.S_IFREG | 0o755, b"\x7fELF", ino=50)),
         ("nœud bloc /dev/mmcblk0", body + m.entry("dev/mmcblk0", stat.S_IFBLK | 0o600, rdev=(179, 0), ino=51)),
         ("nœud caractère /dev/mem", body + m.entry("dev/mem", stat.S_IFCHR | 0o600, rdev=(1, 1), ino=52))]
ents = m.parse(src)
drop = b"".join(m.entry(n, mo, d, rdev=r, ino=i + 1) for i, (n, mo, d, r) in enumerate(ents) if n != "bin/sat-probe")
cases.append(("entrée manquante", drop))
fails = 0
m.check(src)
for desc, data in cases:
    with tempfile.NamedTemporaryFile(suffix=".cpio.gz") as t:
        t.write(gzip.compress(data + m.entry("TRAILER!!!", 0, ino=0))); t.flush()
        try:
            m.check(t.name); print("FAIL non détecté :", desc); fails += 1
        except SystemExit as e:
            print("PASS refusé :", desc) if e.code == 1 else (print("FAIL code", e.code, desc), None)
            fails += e.code != 1
print("RÉSUMÉ R10 négatifs : %d/%d" % (len(cases) - fails, len(cases)))
sys.exit(1 if fails else 0)
