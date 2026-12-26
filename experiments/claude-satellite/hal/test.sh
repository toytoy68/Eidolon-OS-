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
