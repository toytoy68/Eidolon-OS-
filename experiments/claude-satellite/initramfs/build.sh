#!/bin/sh
# Construit l'initramfs de la première image RAM pour un profil — Claude, 20/12/2026.
# Usage : build.sh PROFIL SYSROOTS UI_DIR OUTDIR     (PROFIL = armv7-d16 | armv7-d16-compat | armv5te)
# armv7-d16-compat : noyaux 2.6.2x sans TPIDRURO entretenu (Archos A70S) ; garde
# tp_gate en plus, et essai sous QEMU avec l'auxv privée de HWCAP_TLS (voie kuser).
# Étapes : sat-init, sat-probe, sat-demo (musl statique) → isa_gate → cpio.gz
# déterministe → inventaire R10 → deux constructions identiques → essai --dry-run
# de sat-init sous QEMU sur l'arborescence extraite. AUCUN noyau ici : la taille
# finale de l'image (noyau + DTB + initramfs) se vérifie avec
# ../bootimg/bootimg_fit.py fit --image, une fois noyau et PIT connus.
set -eu
[ $# -eq 4 ] || { echo "usage: $0 armv7-d16|armv7-d16-compat|armv5te SYSROOTS UI_DIR OUTDIR" >&2; exit 2; }
P=$1; S=$2; UI=$3; OUT=$4; HERE=$(cd "$(dirname "$0")" && pwd); X="$HERE/.."
case $P in armv7-d16|armv7-d16-compat) T=arm-linux-gnueabihf; PROF=tegra2; CPU="cortex-a9,vfp-d32=off,neon=off";;
           armv5te)   T=arm-linux-gnueabi;   PROF=armv5te; CPU="arm926,vfp=off";;
           *) echo "profil inconnu" >&2; exit 2;; esac
mkdir -p "$OUT"; U="$OUT/uapi-$P"; rm -rf "$U"; mkdir -p "$U"
for d in linux asm asm-generic sound drm; do cp -r "/usr/$T/include/$d" "$U/"; done
CC="$S/$P/bin/musl-cc"; CF="-Os -std=c99 -Wall -Wextra -Werror -isystem $U -ffunction-sections -fdata-sections -Wl,--gc-sections"
# binaires EMBARQUÉS (dans l'archive) : sans SAT_LAB, donc sans dry-run, sans
# exécution de programme arbitraire, sans framebuffer simulé ni écriture PPM ;
# variantes -lab : uniquement pour les essais hors PID 1 de ce script.
for v in "" -lab; do D=""; [ -n "$v" ] && D="-DSAT_LAB"
  $CC $CF $D -I"$X/hal" "$HERE/sat_init.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" -o "$OUT/sat-init$v-$P"
  PWS=""; [ -f "$UI/../power/panel_power.c" ] && PWS="-DSAT_POWER $UI/../power/panel_power.c $UI/../power/panel_backlight.c $UI/../power/panel_backlight_linux.c"
  $CC $CF $D -I"$UI" -I"$X/hal" "$UI/panel.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" "$X/demo/sat_demo.c" $PWS -o "$OUT/sat-demo$v-$P"
done
$CC $CF -Wno-unused-parameter "$X/probe/sat-probe.c" -o "$OUT/sat-probe-$P"
# choix du tactile (profils GT-N5110 : stylet et touches exclus) — test sur la cible émulée
$CC $CF -I"$X/hal" "$HERE/test_touch.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" -o "$OUT/test-touch-$P"
GATE="python3 $X/neon-gate/isa_gate.py --profile $PROF"
if [ $P = armv5te ]; then
  H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
  GATE="$GATE --musl-rt-libc $S/armv5te/lib/libc.a --musl-rt-sha256 $H5"
fi
M="python3 $HERE/mkinitramfs.py"
# Fail-closed (revue GPT) : chaque garde écrit dans un fichier, son code est
# vérifié AVANT affichage (pas de tube qui masque l'échec en sh POSIX).
# SAT_FAULT=repro|r10|gate|dryrun|embarque|negatifs injecte un échec réel dans la garde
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
guard essai-pid1 qemu-arm -cpu "$CPU" "$OUT/sat-init-lab-$P" $DRY "$R"
sed 's/^/  /' "$OUT/guard-essai-pid1-$P.log"
rm -rf "$R/proc"
ls -l "$OUT/initramfs-$P.cpio.gz" | awk '{print "initramfs " $5 " octets"}'
# shellcheck disable=SC2086
NEG="$OUT/initramfs-$P.cpio.gz"; [ "$F" = negatifs ] && NEG="$OUT/sat-init-$P"
guard negatifs python3 "$HERE/test_r10.py" "$NEG" $(echo $SHAS | sed 's/--sha //g')
# binaires embarqués : aucune branche de banc (chaînes absentes, options refusées)
embedded() {
  for b in "$R/init" "$R/bin/sat-demo"; do
    for k in -- --dry-run --supervise-test --sim-fb --events "P6" "(essai)"; do
      [ "$k" = -- ] && continue
      if strings "$b" | grep -qF -- "$k"; then echo "branche de banc « $k » dans $b"; return 1; fi
    done
  done
  set +e
  qemu-arm -cpu "$CPU" "$R/init" --dry-run "$R" >/dev/null 2>&1; a=$?
  qemu-arm -cpu "$CPU" "$R/init" >/dev/null 2>&1; b=$?
  qemu-arm -cpu "$CPU" "$R/bin/sat-demo" --sim-fb 800x480:16:0 --events /dev/null --out /dev/null >/dev/null 2>&1; c=$?
  set -e
  [ $a = 2 ] && [ $b = 2 ] && [ $c = 2 ] || { echo "codes inattendus : init --dry-run $a, init hors PID 1 $b, sat-demo --sim-fb $c"; return 1; }
  echo "embarqué : aucune branche de banc ; init hors PID 1 → 2 (rien fait), --dry-run et --sim-fb refusés (2)"; }
mkdir -p "$R" && $M --extract "$OUT/initramfs-$P.cpio.gz" "$R.e" $SHAS >/dev/null && rm -rf "$R" && mv "$R.e" "$R"
[ "$F" = embarque ] && cp "$OUT/sat-init-lab-$P" "$R/init"
guard embarque embedded
guard tactile qemu-arm -cpu "$CPU" "$OUT/test-touch-$P"
guard supervision sh "$HERE/test_supervision.sh" "$P" "$OUT"
if [ $P = armv7-d16-compat ]; then
  # TPIDRURO lu seulement par musl (voie vérifiée) dans TOUS les binaires du profil
  guard tp-gate sh "$X/toolchain/tp_gate.sh" "$R/init" "$R/bin/sat-demo" "$R/bin/sat-probe" "$OUT/sat-init-lab-$P" "$OUT/sat-demo-lab-$P" "$OUT/test-touch-$P"
  # même essai PID 1 et même test tactile avec l'auxv d'un noyau 2.6.29 (sans HWCAP_TLS)
  $CC $CF -DSAT_LAB -I"$X/hal" -Wl,-e,_banc_start "$HERE/sat_init.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" \
    "$X/toolchain/banc_no_hwcap_tls.S" -o "$OUT/sat-init-lab-notls-$P"
  $CC $CF -I"$X/hal" -Wl,-e,_banc_start "$HERE/test_touch.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" \
    "$X/toolchain/banc_no_hwcap_tls.S" -o "$OUT/test-touch-notls-$P"
  mkdir -p "$R/proc" && printf 'console=tty0 sat.rotation=0 sat.demo_data\n' >"$R/proc/cmdline"
  guard essai-pid1-sans-hwcap-tls qemu-arm -cpu "$CPU" "$OUT/sat-init-lab-notls-$P" --dry-run "$R"
  rm -rf "$R/proc"
  guard tactile-sans-hwcap-tls qemu-arm -cpu "$CPU" "$OUT/test-touch-notls-$P"
fi
echo "CONSTRUCTION OK ($P)"
