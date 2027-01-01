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
# pré-vol ARMv7 hard-float sans libc (Archos A70S, 30/12/2026) : registre TLS, kuser, ENOSYS, VFP
PF7="-Os -static -nostdlib -ffreestanding -fno-stack-protector -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -marm -Wall -Wextra -Werror -Wl,--build-id=none"
arm-linux-gnueabihf-gcc $PF7 -o "$OUT/preflight7-armv7-d16" "$HERE/preflight7.c" -lgcc
$GATE --profile tegra2 "$OUT/preflight7-armv7-d16"
set +e; qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/preflight7-armv7-d16" >"$OUT/preflight7-qemu.log"; rc=$?; set -e
[ $rc -eq 0 ] && grep -q "^tpidruro_egal_set_tls=1$" "$OUT/preflight7-qemu.log" && grep -q "^vfp_test_ok=1$" "$OUT/preflight7-qemu.log" \
  && grep -q "^verdict=musl_armv7_lancable$" "$OUT/preflight7-qemu.log" || { echo "ÉCHEC pré-vol ARMv7 (rc=$rc)"; cat "$OUT/preflight7-qemu.log"; exit 1; }
echo "OK   pré-vol ARMv7 sous QEMU : registre TLS entretenu, kuser lisible, VFP ok"
# sonde 0.4 : plantage localisé (gestionnaire brut) — faute forcée, puis registre TLS à 0
C7="$S/armv7-d16/bin/musl-cc -O2 -Wall -Wextra -Wno-unused-parameter -isystem $OUT/uapi-armv7-d16"
for t in CRASH TP0; do
  $C7 -DPROBE_TEST_$t -o "$OUT/sat-probe-test-$t" "$HERE/sat-probe.c"
  set +e; qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/sat-probe-test-$t" >"$OUT/test-$t.out" 2>"$OUT/test-$t.err"; rc=$?; set -e
  want=test_crash; [ $t = TP0 ] && want=probe_syscalls
  [ $rc -eq 139 ] && grep -q "^PLANTAGE signal=SIGSEGV .* pc=0x[0-9a-f]* .* etape=$want$" "$OUT/test-$t.err" \
    || { echo "ÉCHEC test $t (rc=$rc)"; cat "$OUT/test-$t.err"; exit 1; }
  echo "OK   sonde 0.4, test $t : code 139, $(grep PLANTAGE "$OUT/test-$t.err" | sed 's/ cpsr=.*etape=/ … étape=/')"
done
# profil armv7-d16-compat (noyaux 2.6.2x sans TPIDRURO entretenu, Archos A70S)
if [ -x "$S/armv7-d16-compat/bin/musl-cc" ]; then
  CC7C="$S/armv7-d16-compat/bin/musl-cc -O2 -Wall -Wextra -Wno-unused-parameter -isystem $OUT/uapi-armv7-d16"
  $CC7C -o "$OUT/sat-probe-armv7-d16-compat" "$HERE/sat-probe.c"
  $CC7C -Wl,-e,_banc_start -o "$OUT/sat-probe-test-compat-notls" "$HERE/sat-probe.c" "$HERE/../toolchain/banc_no_hwcap_tls.S"
  $GATE --profile tegra2 "$OUT/sat-probe-armv7-d16-compat"
  sh "$HERE/../toolchain/tp_gate.sh" "$OUT/sat-probe-armv7-d16-compat"
  for b in sat-probe-armv7-d16-compat sat-probe-test-compat-notls; do
    set +e; qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/$b" >"$OUT/$b.out" 2>"$OUT/$b.err"; rc=$?; set -e
    [ $rc -eq 0 ] && grep -q "^etape=fin$" "$OUT/$b.err" && ! grep -q PLANTAGE "$OUT/$b.err" \
      && python3 -c "import json,sys; json.load(open(sys.argv[1]))" "$OUT/$b.out" || { echo "ÉCHEC $b (rc=$rc)"; cat "$OUT/$b.err"; exit 1; }
  done
  grep -q '"tls": 0' "$OUT/sat-probe-test-compat-notls.out" || { echo "ÉCHEC : banc sans HWCAP_TLS inopérant"; exit 1; }
  echo "OK   sonde 0.4 compat : JSON complet sous QEMU, avec et sans HWCAP_TLS (voie kuser), étape fin, sans NEON"
fi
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
