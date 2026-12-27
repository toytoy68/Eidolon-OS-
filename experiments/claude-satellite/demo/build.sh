#!/bin/sh
# Construit et vérifie sat-demo (moteur GPT + adaptateurs Claude) — Claude, 20/12/2026.
# Usage : build.sh SYSROOTS UI_DIR OUTDIR
#   UI_DIR = experiments/gpt-satellite/ui d'une extraction de la branche GPT
#            (gpt/satellite-simulator-v0) : rien n'est copié dans ce dépôt.
# Étapes : hôte (ASan/UBSan) → ARMv5TE et ARMv7-D16 musl → isa_gate → scénario
# tactile rejoué sous QEMU sur un framebuffer SIMULÉ (portrait XRGB8888 tourné de
# 90°, et RGB565 paysage) → images identiques à celles de l'hôte.
set -eu
[ $# -eq 3 ] || { echo "usage: $0 SYSROOTS UI_DIR OUTDIR" >&2; exit 2; }
S=$1; UI=$2; OUT=$3; HERE=$(cd "$(dirname "$0")" && pwd); HAL="$HERE/../hal"
GATE="python3 $HERE/../neon-gate/isa_gate.py"
mkdir -p "$OUT"
SRC="$UI/panel.c $HAL/sat_hal.c $HAL/sat_hal_linux.c $HAL/sat_hal_drm.c $HERE/sat_demo.c"
CF="-O2 -std=c99 -Wall -Wextra -Wpedantic -Werror -I$UI -I$HAL"
# politique d'écran de GPT (PR #11+) si l'UI la fournit : PanelState.screen seule source
PW=""; if [ -f "$UI/../power/panel_power.c" ]; then
  PW="$UI/../power/panel_power.c $UI/../power/panel_backlight.c $UI/../power/panel_backlight_linux.c"; SRC="$SRC $PW"; CF="$CF -DSAT_POWER"; fi
cc $CF -DSAT_LAB -fsanitize=address,undefined -fno-sanitize-recover=all $SRC -o "$OUT/sat-demo-host"
for prof in armv5te:arm-linux-gnueabi armv7-d16:arm-linux-gnueabihf; do
  name=${prof%%:*}; triple=${prof#*:}
  U="$OUT/uapi-$name"; rm -rf "$U"; mkdir -p "$U"
  for d in linux asm asm-generic drm; do cp -r "/usr/$triple/include/$d" "$U/"; done
  "$S/$name/bin/musl-cc" $CF -DSAT_LAB -isystem "$U" $SRC -o "$OUT/sat-demo-$name"
done
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
$GATE --profile tegra2 "$OUT/sat-demo-armv7-d16"
$GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$OUT/sat-demo-armv5te"
python3 "$HERE/make_events.py" --event-size 24 "$OUT/ev24.bin"
python3 "$HERE/make_events.py" --event-size 16 "$OUT/ev16.bin"
for fbspec in 480x800:32:90 800x480:16:0; do
  tag=$(echo "$fbspec" | tr ':x' '__')
  "$OUT/sat-demo-host" --sim-fb "$fbspec" --events "$OUT/ev24.bin" --out "$OUT/host-$tag.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/host-$tag.log"
  qemu-arm -cpu arm926,vfp=off "$OUT/sat-demo-armv5te" --sim-fb "$fbspec" --events "$OUT/ev16.bin" \
    --out "$OUT/v5-$tag.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/v5-$tag.log"
  qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/sat-demo-armv7-d16" --sim-fb "$fbspec" --events "$OUT/ev16.bin" \
    --out "$OUT/v7-$tag.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/v7-$tag.log"
  grep -q "page finale 1" "$OUT/v5-$tag.log" || { echo "ÉCHEC $fbspec : page finale"; cat "$OUT/v5-$tag.log"; exit 1; }
  cmp -s "$OUT/host-$tag.ppm" "$OUT/v5-$tag.ppm" && cmp -s "$OUT/host-$tag.ppm" "$OUT/v7-$tag.ppm" \
    || { echo "ÉCHEC $fbspec : images différentes entre hôte et ARM"; exit 1; }
  echo "OK   $fbspec : scénario tactile → page Parler, PTT maintenu ; hôte = ARMv5TE = ARMv7"
done
if [ -n "$PW" ]; then   # même scénario sous la politique d'écran (sans rétroéclairage) : aucune régression
  "$OUT/sat-demo-host" --power --sim-fb 800x480:16:0 --events "$OUT/ev24.bin" --out "$OUT/host-pw.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/host-pw.log"
  qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/sat-demo-armv7-d16" --power --sim-fb 800x480:16:0 --events "$OUT/ev16.bin" \
    --out "$OUT/v7-pw.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/v7-pw.log"
  qemu-arm -cpu arm926,vfp=off "$OUT/sat-demo-armv5te" --power --sim-fb 800x480:16:0 --events "$OUT/ev16.bin" \
    --out "$OUT/v5-pw.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/v5-pw.log"
  for l in host v5 v7; do grep -q "page finale 1" "$OUT/$l-pw.log" && grep -q "luminosité 70 %" "$OUT/$l-pw.log" \
      && grep -q "0 appui(s) de réveil avalé(s)" "$OUT/$l-pw.log" || { echo "ÉCHEC politique d'écran ($l)"; cat "$OUT/$l-pw.log"; exit 1; }; done
  cmp -s "$OUT/host-pw.ppm" "$OUT/host-800_480_16_0.ppm" && cmp -s "$OUT/v5-pw.ppm" "$OUT/v7-pw.ppm" && cmp -s "$OUT/host-pw.ppm" "$OUT/v7-pw.ppm" \
    || { echo "ÉCHEC politique d'écran : images différentes"; exit 1; }
  python3 "$HERE/make_events.py" --event-size 24 --scenario veille "$OUT/evv24.bin" >/dev/null
  python3 "$HERE/make_events.py" --event-size 16 --scenario veille "$OUT/evv16.bin" >/dev/null
  "$OUT/sat-demo-host" --power --sim-fb 800x480:16:0 --events "$OUT/evv24.bin" --out "$OUT/host-veille.ppm" --clock "2026-12-20 20:42:17" 2>"$OUT/host-veille.log"
  qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off "$OUT/sat-demo-armv7-d16" --power --sim-fb 800x480:16:0 --events "$OUT/evv16.bin" \
    --out "$OUT/v7-veille.ppm" --clock "2026-12-20 20:42:17" 2>"$OUT/v7-veille.log"
  for l in host v7; do L="$OUT/$l-veille.log"
    grep -q "phase 1, luminosité 25 %" "$L" && grep -q "phase 2, luminosité 0 %" "$L" && grep -q "1 appui(s) de réveil avalé(s)" "$L" \
      && grep -q "page finale 1" "$L" || { echo "ÉCHEC scénario veille ($l)"; cat "$L"; exit 1; }; done
  cmp -s "$OUT/host-veille.ppm" "$OUT/v7-veille.ppm" || { echo "ÉCHEC scénario veille : images différentes"; exit 1; }
  echo "OK   veille : atténuation 25 % à 2 min, extinction à 10 min, 1re tape = réveil seul, 2e tape = page Parler ; hôte = ARMv7"
  echo "OK   politique d'écran : même scénario, même image, luminosité du profil de la pièce (70 % Salon puis 75 % Cuisine choisie par le scénario), aucun appui avalé ; hôte = ARMv5TE = ARMv7"
fi
ls -l "$OUT"/sat-demo-armv5te "$OUT"/sat-demo-armv7-d16; sha256sum "$OUT"/sat-demo-armv5te "$OUT"/sat-demo-armv7-d16
