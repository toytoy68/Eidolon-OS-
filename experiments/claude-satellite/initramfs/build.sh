#!/bin/sh
# Construit l'initramfs de la première image RAM pour un profil — Claude, 20/12/2026.
# Usage : build.sh PROFIL SYSROOTS UI_DIR OUTDIR     (PROFIL = armv7-d16 | armv5te)
# Étapes : sat-init, sat-probe, sat-demo (musl statique) → isa_gate → cpio.gz
# déterministe → inventaire R10 → deux constructions identiques → essai --dry-run
# de sat-init sous QEMU sur l'arborescence extraite. AUCUN noyau ici : la taille
# finale de l'image (noyau + DTB + initramfs) se vérifie avec
# ../bootimg/bootimg_fit.py fit --image, une fois noyau et PIT connus.
set -eu
[ $# -eq 4 ] || { echo "usage: $0 armv7-d16|armv5te SYSROOTS UI_DIR OUTDIR" >&2; exit 2; }
P=$1; S=$2; UI=$3; OUT=$4; HERE=$(cd "$(dirname "$0")" && pwd); X="$HERE/.."
case $P in armv7-d16) T=arm-linux-gnueabihf; PROF=tegra2; CPU="cortex-a9,vfp-d32=off,neon=off";;
           armv5te)   T=arm-linux-gnueabi;   PROF=armv5te; CPU="arm926,vfp=off";;
           *) echo "profil inconnu" >&2; exit 2;; esac
mkdir -p "$OUT"; U="$OUT/uapi-$P"; rm -rf "$U"; mkdir -p "$U"
for d in linux asm asm-generic sound drm; do cp -r "/usr/$T/include/$d" "$U/"; done
CC="$S/$P/bin/musl-cc"; CF="-Os -std=c99 -Wall -Wextra -Werror -isystem $U -ffunction-sections -fdata-sections -Wl,--gc-sections"
$CC $CF -I"$X/hal" "$HERE/sat_init.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" -o "$OUT/sat-init-$P"
$CC $CF -Wno-unused-parameter "$X/probe/sat-probe.c" -o "$OUT/sat-probe-$P"
$CC $CF -I"$UI" -I"$X/hal" "$UI/panel.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/demo/sat_demo.c" -o "$OUT/sat-demo-$P"
GATE="python3 $X/neon-gate/isa_gate.py --profile $PROF"
if [ $P = armv5te ]; then
  H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
  GATE="$GATE --musl-rt-libc $S/armv5te/lib/libc.a --musl-rt-sha256 $H5"
fi
M="python3 $HERE/mkinitramfs.py"
# Fail-closed (revue GPT) : chaque garde écrit dans un fichier, son code est
# vérifié AVANT affichage (pas de tube qui masque l'échec en sh POSIX).
# SAT_FAULT=repro|r10|gate|dryrun|negatifs injecte un échec réel dans la garde
# nommée (test_build_failclosed.sh vérifie que la construction échoue).
F=${SAT_FAULT:-}
guard() { name=$1; shift; log="$OUT/guard-$name-$P.log"
  if "$@" >"$log" 2>&1; then tail -1 "$log" | sed "s/^/[$name] /"
  else rc=$?; echo "ÉCHEC garde « $name » (code $rc) :" >&2; sed 's/^/  /' "$log" >&2; exit 1; fi; }
SHA() { sha256sum "$1" | cut -d' ' -f1; }
SHAS="--sha init=$(SHA "$OUT/sat-init-$P") --sha bin/sat-probe=$(SHA "$OUT/sat-probe-$P") --sha bin/sat-demo=$(SHA "$OUT/sat-demo-$P")"
guard construction $M --init "$OUT/sat-init-$P" --probe "$OUT/sat-probe-$P" --demo "$OUT/sat-demo-$P" --out "$OUT/initramfs-$P.cpio.gz"
guard construction2 $M --init "$OUT/sat-init-$P" --probe "$OUT/sat-probe-$P" --demo "$OUT/sat-demo-$P" --out "$OUT/initramfs-$P.again.cpio.gz"
[ "$F" = repro ] && printf X >>"$OUT/initramfs-$P.again.cpio.gz"
guard reproductible cmp "$OUT/initramfs-$P.cpio.gz" "$OUT/initramfs-$P.again.cpio.gz"
echo "REPRODUCTIBLE : deux archives identiques"
rm -f "$OUT/initramfs-$P.again.cpio.gz"
R="$OUT/racine-$P"; rm -rf "$R"
[ "$F" = r10 ] && SHAS_X="--sha init=$(printf '%064d' 0) --sha bin/sat-probe=$(SHA "$OUT/sat-probe-$P") --sha bin/sat-demo=$(SHA "$OUT/sat-demo-$P")" || SHAS_X=$SHAS
# shellcheck disable=SC2086
guard r10-extraction $M --extract "$OUT/initramfs-$P.cpio.gz" "$R" $SHAS_X
[ "$F" = gate ] && cp /bin/true "$R/bin/intrus"
guard isa $GATE "$R"
# essai de sat-init hors PID 1 : aucun montage, aucun exec ; racine extraite
mkdir -p "$R/proc" && printf 'console=tty0 sat.rotation=90 sat.demo_data\n' >"$R/proc/cmdline"
DRY="--dry-run"; [ "$F" = dryrun ] && DRY="--dry-runX"
guard essai-pid1 qemu-arm -cpu "$CPU" "$R/init" $DRY "$R"
sed 's/^/  /' "$OUT/guard-essai-pid1-$P.log"
rm -rf "$R/proc"
ls -l "$OUT/initramfs-$P.cpio.gz" | awk '{print "initramfs " $5 " octets"}'
# shellcheck disable=SC2086
NEG="$OUT/initramfs-$P.cpio.gz"; [ "$F" = negatifs ] && NEG="$OUT/sat-init-$P"
guard negatifs python3 "$HERE/test_r10.py" "$NEG" $(echo $SHAS | sed 's/--sha //g')
guard supervision sh "$HERE/test_supervision.sh" "$P" "$OUT"
echo "CONSTRUCTION OK ($P)"
