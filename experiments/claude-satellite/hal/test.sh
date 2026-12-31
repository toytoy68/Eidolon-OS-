#!/bin/sh
# Tests des adaptateurs écran/tactile : hôte (ASan+UBSan), puis ARMv5TE et ARMv7-D16
# avec les sysroots musl, barrière ISA, exécution sous QEMU (Claude, 20/12/2026).
# Usage : test.sh SYSROOTS
set -eu
[ $# -eq 1 ] || { echo "usage: $0 SYSROOTS" >&2; exit 2; }
S=$1; HERE=$(cd "$(dirname "$0")" && pwd); GATE="python3 $HERE/../neon-gate/isa_gate.py"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
SRC="$HERE/sat_hal.c $HERE/sat_hal_linux.c $HERE/test_hal.c"
CF="-O2 -std=c99 -Wall -Wextra -Wpedantic -Werror"
cc $CF -fsanitize=address,undefined -fno-sanitize-recover=all $SRC -o "$W/host"
cc $CF -fsanitize=address,undefined -fno-sanitize-recover=all -Wl,--wrap=ioctl "$HERE/sat_hal_linux.c" "$HERE/sat_hal.c" "$HERE/test_pan.c" -o "$W/pan"
cc $CF -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/sat_hal.c" "$HERE/test_t560.c" -o "$W/t560"
"$W/t560" | tail -1
WR="-Wl,--wrap=ioctl,--wrap=open,--wrap=close,--wrap=mmap,--wrap=munmap"
cc $CF -fsanitize=address,undefined -fno-sanitize-recover=all $WR "$HERE/sat_hal.c" "$HERE/sat_hal_drm.c" "$HERE/test_drm.c" -o "$W/drm"
"$W/drm"
"$W/pan"
"$W/host"
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
[ -n "$H5" ] || { echo "MANIFEST.txt introuvable" >&2; exit 1; }
for prof in armv5te:arm-linux-gnueabi armv7-d16:arm-linux-gnueabihf; do
  name=${prof%%:*}; triple=${prof#*:}
  U="$W/uapi-$name"; mkdir -p "$U"
  for d in linux asm asm-generic drm; do cp -r "/usr/$triple/include/$d" "$U/"; done
  "$S/$name/bin/musl-cc" $CF -isystem "$U" $SRC -o "$W/test-hal-$name"
  "$S/$name/bin/musl-cc" $CF -isystem "$U" $WR "$HERE/sat_hal.c" "$HERE/sat_hal_drm.c" "$HERE/test_drm.c" -o "$W/test-drm-$name"
done
$GATE --profile tegra2 "$W/test-hal-armv7-d16"
$GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/test-hal-armv5te"
$GATE --profile tegra2  --run-qemu "$W/test-hal-armv7-d16" --expect ok
$GATE --profile armv5te --run-qemu "$W/test-hal-armv5te"   --expect ok
$GATE --profile tegra2  --run-qemu "$W/test-drm-armv7-d16" --expect ok
$GATE --profile armv5te --run-qemu "$W/test-drm-armv5te"   --expect ok
# profil armv7-d16-compat (Archos A70S, noyau 2.6.29) : mêmes tests, voie kuser
# exercée par l'entrée de banc sans HWCAP_TLS, garde tp_gate
if [ -x "$S/armv7-d16-compat/bin/musl-cc" ]; then
  U="$W/uapi-armv7-d16"; C="$S/armv7-d16-compat/bin/musl-cc"; B="$HERE/../toolchain/banc_no_hwcap_tls.S"
  $C $CF -isystem "$U" $SRC -o "$W/test-hal-compat"
  $C $CF -isystem "$U" -Wl,-e,_banc_start $SRC "$B" -o "$W/test-hal-compat-notls"
  sh "$HERE/../toolchain/tp_gate.sh" "$W/test-hal-compat" "$W/test-hal-compat-notls"
  $GATE --profile tegra2 --run-qemu "$W/test-hal-compat" --expect ok
  $GATE --profile tegra2 --run-qemu "$W/test-hal-compat-notls" --expect ok
fi
# sat-touchlog (journal tactile lecture seule, A70S) : relecture d'une séquence « Win7 »
# synthétique (variante de banc), binaire livré sans branche de banc, gardes ISA/TP
if [ -x "$S/armv7-d16-compat/bin/musl-cc" ]; then
  C="$S/armv7-d16-compat/bin/musl-cc"; U="$W/uapi-armv7-d16"
  TL="$HERE/sat_touchlog.c $HERE/sat_hal.c $HERE/sat_hal_linux.c"
  $C $CF -std=gnu99 -isystem "$U" $TL -o "$W/sat-touchlog-armv7-d16-compat"
  $C $CF -std=gnu99 -isystem "$U" -DSAT_LAB $TL -o "$W/sat-touchlog-lab"
  ! strings "$W/sat-touchlog-armv7-d16-compat" | grep -q -e lab-file || { echo "ÉCHEC : branche de banc dans sat-touchlog"; exit 1; }
  sh "$HERE/../toolchain/tp_gate.sh" "$W/sat-touchlog-armv7-d16-compat" >/dev/null
  $GATE --profile tegra2 "$W/sat-touchlog-armv7-d16-compat" >/dev/null
  python3 - "$W/win7.bin" <<'PY'
import struct,sys
E=[]
def ev(t,c,v): E.append(struct.pack('<IIHHi',0,0,t,c,v))
def frame(x,y,touch=True):
    ev(3,0x39,0); ev(3,0x30,1 if touch else 0); ev(3,0x35,x); ev(3,0x36,y); ev(0,2,0); ev(1,0x14a,1 if touch else 0)
    if touch: ev(3,0,x); ev(3,1,y)
    ev(0,0,0)
frame(6655,3839); frame(7655,3839); frame(8655,3839); frame(8655,3839,False)
frame(13311,7679); ev(0,2,0); ev(1,0x14a,0); ev(0,0,0)
open(sys.argv[1],'wb').write(b''.join(E))
PY
  qemu-arm -cpu cortex-a8,vfp-d32=off,neon=off "$W/sat-touchlog-lab" --lab-file "$W/win7.bin" | grep "^geste" | cut -d' ' -f3- | tr '\n' ';' >"$W/tl.txt"
  [ "$(cat "$W/tl.txt")" = "DOWN 399 239;MOVE 459 239;MOVE 520 239;UP 520 239;DOWN 799 479;UP 799 479;" ] || { echo "ÉCHEC sat-touchlog : $(cat "$W/tl.txt")"; exit 1; }
  for a in "--dev /dev/input/event32" "--dev /dev/input/event03" "--dev /dev/mem" "--dev /dev/input/event3 --seconds 61"; do
    set +e; qemu-arm "$W/sat-touchlog-armv7-d16-compat" $a >/dev/null 2>&1; rc=$?; set -e
    [ $rc = 2 ] || { echo "ÉCHEC sat-touchlog accepte « $a »"; exit 1; }; done
  # capture RÉELLE de l'A70S (31/12) : contacts_noyau = -1, relâchement par TOUCH_MAJOR 0 ;
  # gestes attendus figés (1er contact avalé comme preuve « tous levés », 2 doigts sans geste)
  python3 - "$HERE/fixtures/a70s-touch-2026-12-31.txt" "$W/a70s.bin" <<'PY'
import struct,sys
E=[struct.pack('<IIHHi',0,0,int(f[2]),int(f[3]),int(f[4])) for f in (l.split() for l in open(sys.argv[1]) if l.startswith('ev '))]
assert len(E) == 820, len(E)
open(sys.argv[2],'wb').write(b''.join(E))
PY
  cc $CF -std=gnu99 -fsanitize=address,undefined -fno-sanitize-recover=all -DSAT_LAB $TL -o "$W/tl-host"
  for r in "$W/tl-host" "qemu-arm -cpu cortex-a8,vfp-d32=off,neon=off $W/sat-touchlog-lab"; do
    $r --lab-file "$W/a70s.bin" --lab-contacts -1 | grep "^geste" | cut -d' ' -f3- >"$W/a70s.gestes"
    cmp -s "$W/a70s.gestes" "$HERE/fixtures/a70s-touch-2026-12-31.gestes" || { echo "ÉCHEC relecture A70S ($r)"; diff "$HERE/fixtures/a70s-touch-2026-12-31.gestes" "$W/a70s.gestes" | head; exit 1; }
  done
  grep -c . "$HERE/fixtures/a70s-touch-2026-12-31.gestes" >/dev/null
  echo "OK   capture réelle A70S (820 événements, contacts_noyau=-1) : $(wc -l <"$HERE/fixtures/a70s-touch-2026-12-31.gestes") gestes attendus (tape, glissement, coin) sur hôte ASan et ARM compat"
  # contre-essai réel (31/12, 3801 événements) : la relecture doit redonner EXACTEMENT les
  # 345 gestes que l'appareil lui-même a décodés (référence = sortie matérielle, pas la nôtre)
  python3 - "$HERE/fixtures/a70s-touch2-2026-12-31.txt" "$W/a2.bin" "$W/a2.dev" <<'PY'
import struct,sys
L=open(sys.argv[1]).read().splitlines()
E=[struct.pack('<IIHHi',0,0,int(f[2]),int(f[3]),int(f[4])) for f in (l.split() for l in L if l.startswith('ev '))]
G=[' '.join(l.split()[2:5]) for l in L if l.startswith('geste ')]
assert len(E) == 3801 and len(G) == 345, (len(E), len(G))
open(sys.argv[2],'wb').write(b''.join(E)); open(sys.argv[3],'w').write('\n'.join(G)+'\n')
PY
  for r in "$W/tl-host" "qemu-arm -cpu cortex-a8,vfp-d32=off,neon=off $W/sat-touchlog-lab"; do
    $r --lab-file "$W/a2.bin" --lab-contacts -1 | grep "^geste" | cut -d' ' -f3-5 >"$W/a2.rep"
    cmp -s "$W/a2.dev" "$W/a2.rep" || { echo "ÉCHEC relecture du contre-essai A70S ($r)"; diff "$W/a2.dev" "$W/a2.rep" | head; exit 1; }
  done
  echo "OK   contre-essai réel A70S : relecture = 345 gestes décodés sur l'appareil (28 DOWN, 287 MOVE, 28 UP, 2 CANCEL), hôte ASan et ARM compat"
  echo "OK   sat-touchlog : séquence Win7 MT A → DOWN centre, 2 MOVE, UP (TOUCH_MAJOR 0), DOWN coin, UP ; arguments hors event0..31 / 60 s refusés ; tp_gate, isa_gate"
  cp "$W/sat-touchlog-armv7-d16-compat" "${TOUCHLOG_OUT:-/dev/null}" 2>/dev/null || true
fi
