#!/bin/sh
# Construit sat-probe pour les deux profils avec les sysroots musl, vérifie l'ISA,
# et l'exécute sous QEMU user (Claude, 20/12/2026).
# Usage : build.sh SYSROOTS OUTDIR
# En-têtes UAPI : linux/, asm/, asm-generic/, sound/, drm/ copiés depuis les paquets
# linux-libc-dev-*-cross d'Ubuntu (noyau récent). Les structures dont la taille a
# changé depuis 2.6.2x sont doublées dans le code (ex. input_absinfo 20/24 octets).
set -eu
[ $# -eq 2 ] || { echo "usage: $0 SYSROOTS OUTDIR" >&2; exit 2; }
S=$1; OUT=$2; HERE=$(cd "$(dirname "$0")" && pwd)
GATE="python3 $HERE/../neon-gate/isa_gate.py"
mkdir -p "$OUT"
for prof in armv5te:arm-linux-gnueabi armv7-d16:arm-linux-gnueabihf; do
  name=${prof%%:*}; triple=${prof#*:}
  U="$OUT/uapi-$name"; rm -rf "$U"; mkdir -p "$U"
  for d in linux asm asm-generic sound drm; do cp -r "/usr/$triple/include/$d" "$U/"; done
  "$S/$name/bin/musl-cc" -O2 -Wall -Wextra -Wno-unused-parameter -isystem "$U" \
    -o "$OUT/sat-probe-$name" "$HERE/sat-probe.c"
done
$GATE --profile tegra2  "$OUT/sat-probe-armv7-d16"
$GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" "$OUT/sat-probe-armv5te"
$GATE --profile tegra2  --run-qemu "$OUT/sat-probe-armv7-d16" --expect ok >"$OUT/qemu-tegra2.log"
$GATE --profile armv5te --run-qemu "$OUT/sat-probe-armv5te"   --expect ok >"$OUT/qemu-arm926.log"
ls -l "$OUT"/sat-probe-* ; sha256sum "$OUT"/sat-probe-*
# Contrôle HWCAP sous les modèles émulés (demande GPT) : le modèle doit bien
# représenter la cible, et la sonde (qui appelle sigsetjmp) doit s'exécuter.
python3 - "$OUT" <<'PY'
import json, re, sys
out = sys.argv[1]
def load(name):
    txt = open(f"{out}/{name}").read()
    return json.loads(txt[txt.index("{"):txt.rindex("}") + 1])
t2, a5 = load("qemu-tegra2.log"), load("qemu-arm926.log")
h, g = t2["hwcap_decode"], a5["hwcap_decode"]
checks = [("tegra2 neon=0", h["neon"] == 0), ("tegra2 vfpd32=0", h["vfpd32"] == 0),
          ("tegra2 vfpv3d16=1", h["vfpv3d16"] == 1), ("tegra2 tls=1", h["tls"] == 1),
          ("arm926 vfp=0", g["vfp"] == 0), ("arm926 tls=0 (chemin kuser de musl)", g["tls"] == 0),
          ("arm926 kuser_helpers_version>=3", isinstance(a5.get("kuser_helpers_version"), int)
                                              and a5["kuser_helpers_version"] >= 3)]
bad = [n for n, ok in checks if not ok]
for n, ok in checks: print(("OK   " if ok else "ÉCHEC ") + n)
sys.exit(1 if bad else 0)
PY
