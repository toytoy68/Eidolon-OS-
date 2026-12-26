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
# pré-vol ARMv5TE sans libc (+ variante de test lisant une adresse non mappée)
PF="-Os -static -nostdlib -ffreestanding -fno-stack-protector -march=armv5te -mfloat-abi=soft -marm"
arm-linux-gnueabi-gcc $PF -o "$OUT/preflight-armv5te" "$HERE/preflight.c" -lgcc
arm-linux-gnueabi-gcc $PF -DKUSER_VERSION_ADDR=0x4 -o "$OUT/preflight-test-segv" "$HERE/preflight.c" -lgcc
$GATE --profile armv5te "$OUT/preflight-armv5te"
$GATE --profile armv5te --run-qemu "$OUT/preflight-armv5te" --expect ok >"$OUT/preflight-qemu.log"
set +e; qemu-arm -cpu arm926,vfp=off "$OUT/preflight-test-segv" >"$OUT/preflight-segv.log" 2>/dev/null; rc=$?; set -e
if [ $rc -eq 139 ] && [ "$(tail -1 "$OUT/preflight-segv.log")" = "kuser_read=debut" ]; then
  echo "OK   pré-vol : page absente → SIGSEGV, dernière ligne kuser_read=debut"
else echo "ÉCHEC pré-vol négatif (rc=$rc)"; exit 1; fi
$GATE --profile tegra2  "$OUT/sat-probe-armv7-d16"
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
[ -n "$H5" ] || { echo "MANIFEST.txt du build validé introuvable ou incomplet" >&2; exit 1; }
$GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$OUT/sat-probe-armv5te"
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
