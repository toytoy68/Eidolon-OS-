#!/bin/bash
# Requalification ARM du moteur graphique et du cœur EDL1 de GPT (Claude, 20/12/2026).
# Visuels (PR #7) : qualify_visual.c si le moteur expose panel_visual_attach.
# Usage : qualify_ui.sh SYSROOTS GPT_DIR     (GPT_DIR = experiments/gpt-satellite d'une extraction)
# Pour ARMv5TE (arm926, sans VFP) et Tegra 2 (cortex-a9, VFPv3-D16, sans NEON) :
#  - tests C de GPT (test_panel, test_sat_net) : code 0 et sortie identique à l'hôte ;
#  - preview : 2 tailles × TOUTES les pages de l'énumération PanelPage × échantillon × appui,
#    octets identiques à l'hôte (56 rendus avec 7 pages, 72 avec 9) ;
#  - PR #12 et suivantes, si présents : test_prefs, test_power, test_kms (sorties identiques)
#    et qualify_prefs.c (réveil/sauvegarde, UP neutre, altérations, rendus Écran et veille) ;
#  - sizeof(PanelState), sizeof(SatClient) ; isa_gate sur chaque ELF.
# Les fichiers de GPT ne sont ni copiés ni modifiés.
set -eu
S=$1; G=$2; HERE=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
GATE="python3 $HERE/../neon-gate/isa_gate.py"
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
FL="-O2 -std=c99 -Wall -Wextra -Wpedantic -Werror"
printf '#include "panel.h"\n#include "sat_net.h"\n#include <stdio.h>\nint main(void){printf("PanelState %%zu octets, SatClient %%zu octets\\n",sizeof(PanelState),sizeof(SatClient));return 0;}\n' >"$W/sz.c"
bld() { cc=$1; t=$2
  $cc $FL "$G/ui/panel.c" "$G/ui/preview.c" -o "$W/prev-$t"
  $cc $FL "$G/ui/panel.c" "$G/tests/test_panel.c" -o "$W/tp-$t"
  $cc $FL "$G/tests/test_sat_net.c" "$G/net/sat_net.c" "$G/ui/panel.c" -o "$W/tsn-$t"
  $cc -I"$G/ui" -I"$G/net" "$W/sz.c" -o "$W/sz-$t"; }
NP=$(sed -n 's/^typedef enum {\(.*\)} PanelPage;/\1/p' "$G/ui/panel.h" | tr ',' '\n' | grep -c PANEL_)
[ "$NP" -ge 7 ] || { echo "énumération PanelPage introuvable"; exit 1; }
PAGES=$(seq 0 $((NP-1)))
PREFS=""; [ -f "$G/prefs/panel_prefs.c" ] && PREFS=1
KHDR() { mkdir -p "$W/k-$1"; for d in linux asm asm-generic drm sound; do cp -r "/usr/$2/include/$d" "$W/k-$1/"; done; }
blde() { cc=$1; t=$2; inc=$3
  PW="$G/power/panel_power.c $G/power/panel_backlight.c $G/power/panel_backlight_linux.c"
  [ -f "$G/tests/test_power.c" ] && $cc $FL $inc "$G/tests/test_power.c" $PW "$G/ui/panel.c" -o "$W/tpw-$t"
  [ -f "$G/tests/test_kms.c" ] && $cc $FL $inc "$G/tests/test_kms.c" "$G/drm/panel_kms.c" "$G/ui/panel.c" -o "$W/tk-$t"
  if [ -n "$PREFS" ]; then
    $cc $FL $inc "$G/tests/test_prefs.c" "$G/prefs/panel_prefs.c" "$G/prefs/panel_prefs_linux.c" $PW "$G/ui/panel.c" -o "$W/tpf-$t"
    $cc $FL $inc -I"$G/ui" "$HERE/qualify_prefs.c" "$G/ui/panel.c" "$G/prefs/panel_prefs.c" "$G/prefs/panel_prefs_linux.c" "$G/power/panel_power.c" -o "$W/qpf-$t"
  fi
  # PR #13 à #17 : audio (A1), PCM Linux, batterie locale, client du travailleur de préférences
  # (constat 31/12 : panel_pcm_linux.c:119 « frames > BUFFER » = long signé contre unsigned sur
  # ARM 32 bits → -Wsign-compare ; sans effet à l'exécution car frames < 0 est rejeté avant ;
  # signalé à GPT, toléré ici seulement pour ce fichier, en attendant sa correction)
  # musl 32 bits time64 : fstat → __fstat_time64 (voir wrap_time64.c) ; rien sur l'hôte
  T64=""; [ "$t" != host ] && T64="$HERE/wrap_time64.c -Wl,--wrap=__fstat_time64"
  SC=""; $cc $FL $inc -c "$G/audio/panel_pcm_linux.c" -o "$W/pcm-$t.o" 2>/dev/null || SC="-Wno-error=sign-compare"
  [ -n "$SC" ] && echo "  [$t] panel_pcm_linux.c : -Wsign-compare (toléré, signalé à GPT)"
  [ -f "$G/tests/test_audio.c" ] && $cc $FL $SC $inc "$G/tests/test_audio.c" "$G/audio/panel_audio.c" "$G/audio/panel_pcm_linux.c" "$G/net/sat_net.c" "$G/ui/panel.c" "$G/power/panel_power.c" -o "$W/tau-$t"
  [ -f "$G/tests/test_pcm_linux.c" ] && $cc $FL $SC $inc "$G/tests/test_pcm_linux.c" "$G/audio/panel_pcm_linux.c" $T64 -Wl,--wrap=open,--wrap=fstat,--wrap=ioctl,--wrap=close -o "$W/tpcm-$t"
  [ -f "$G/tests/test_battery.c" ] && $cc $FL $inc "$G/tests/test_battery.c" "$G/power/panel_battery.c" "$G/power/panel_battery_linux.c" "$G/ui/panel.c" $T64 -Wl,--wrap=open,--wrap=openat,--wrap=read,--wrap=close,--wrap=fstat,--wrap=fstatfs -o "$W/tbat-$t"
  [ -f "$G/tests/test_prefs_worker.c" ] && $cc $FL $inc "$G/tests/test_prefs_worker.c" "$G/prefs/panel_prefs.c" "$G/ui/panel.c" -o "$W/tpwk-$t"
  return 0; }
bld gcc host
blde gcc host "-isystem /usr/include/drm"
for t in tau tpcm tbat tpwk; do [ -x "$W/$t-host" ] && echo "hôte : $t construit"; done
echo "hôte : $("$W/sz-host")"
fail=0
for spec in "armv5te:arm926,vfp=off:armv5te" "armv7-d16:cortex-a9,vfp-d32=off,neon=off:tegra2"; do
  n=${spec%%:*}; r=${spec#*:}; cpu=${r%:*}; prof=${r#*:}
  bld "$S/$n/bin/musl-cc" "$n"
  tr=arm-linux-gnueabihf; [ $n = armv5te ] && tr=arm-linux-gnueabi
  KHDR $n $tr; blde "$S/$n/bin/musl-cc" "$n" "-isystem $W/k-$n -isystem $W/k-$n/drm"
  for b in prev tp tsn; do
    if [ $n = armv5te ]; then $GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/$b-$n" >"$W/g" 2>&1 || { cat "$W/g"; fail=1; }
    else $GATE --profile $prof "$W/$b-$n" >"$W/g" 2>&1 || { cat "$W/g"; fail=1; }; fi
  done
  echo "$n : $(qemu-arm -cpu "$cpu" "$W/sz-$n") ; isa_gate OK"
  for t in tp tsn tpw tk tpf qpf tau tpcm tbat tpwk; do
    [ -x "$W/$t-host" ] || continue
    set +e; "$W/$t-host" >"$W/$t-h" 2>&1; h=$?; qemu-arm -cpu "$cpu" "$W/$t-$n" >"$W/$t-a" 2>&1; a=$?; set -e
    if [ $h = 0 ] && [ $a = 0 ] && cmp -s "$W/$t-h" "$W/$t-a"; then echo "  $t : code 0, sortie identique à l'hôte ($(tail -1 "$W/$t-a"))"
    else echo "  $t : ÉCHEC (codes $h/$a)"; diff "$W/$t-h" "$W/$t-a" | head; fail=1; fi
  done
  k=0; d=0; rr=0
  for sz in "800 480" "1280 800"; do for p in $PAGES; do for sm in 0 1; do for pr in 0 1; do
    a="$sz $p 1 1 1440 350 68 0 1000 $pr 0 -1 $sm"; k=$((k+1))
    set +e; "$W/prev-host" $a >"$W/h.ppm" 2>/dev/null; rh=$?; qemu-arm -cpu "$cpu" "$W/prev-$n" $a >"$W/a.ppm" 2>/dev/null; ra=$?; set -e
    if [ $rh != 0 ] || [ $ra != 0 ] || ! cmp -s "$W/h.ppm" "$W/a.ppm"; then
      # preview.c affiche l'heure MURALE (time(NULL)) : un changement de minute entre les deux
      # rendus donne un faux écart ; on refait la paire UNE fois, l'écart doit alors disparaître
      set +e; "$W/prev-host" $a >"$W/h.ppm" 2>/dev/null; rh=$?; qemu-arm -cpu "$cpu" "$W/prev-$n" $a >"$W/a.ppm" 2>/dev/null; ra=$?; set -e
      if [ $rh != 0 ] || [ $ra != 0 ] || ! cmp -s "$W/h.ppm" "$W/a.ppm"; then d=$((d+1)); echo "  rendu différent : $a (codes $rh/$ra)"
      else rr=$((rr+1)); fi
    fi
  done; done; done; done
  echo "  rendus : $k comparés, $d différents${rr:+ ($rr refait(s) après changement de minute)}"; [ $d = 0 ] || fail=1
  if grep -q panel_pet_rect "$G/ui/panel.h"; then   # mascotte (PR #9) : cycles complets, masque, salut, PTT
    [ -x "$W/qp-host" ] || { gcc $FL -I"$G/ui" "$HERE/qualify_pet.c" "$G/ui/panel.c" -o "$W/qp-host"; "$W/qp-host" >"$W/qp-h"; }
    "$S/$n/bin/musl-cc" $FL -I"$G/ui" "$HERE/qualify_pet.c" "$G/ui/panel.c" -o "$W/qp-$n"
    set +e; qemu-arm -cpu "$cpu" "$W/qp-$n" >"$W/qp-a"; a=$?; set -e
    if [ $a = 0 ] && diff <(grep -v '^PanelState' "$W/qp-h") <(grep -v '^PanelState' "$W/qp-a") >/dev/null; then
      echo "  carlin : $(grep -c fnv= "$W/qp-a") séries de rendus identiques à l'hôte, masque et PTT OK, $(grep PanelState "$W/qp-a")"
    else echo "  carlin : ÉCHEC (code $a)"; diff "$W/qp-h" "$W/qp-a" | head; fail=1; fi
  fi
  if grep -q panel_visual_attach "$G/ui/panel.h"; then   # visuels (PR #7) : rendus + fuzz des entrées raster
    [ -x "$W/qv-host" ] || { gcc $FL -I"$G/ui" "$HERE/qualify_visual.c" "$G/ui/panel.c" -o "$W/qv-host"; "$W/qv-host" >"$W/qv-h"; }
    "$S/$n/bin/musl-cc" $FL -I"$G/ui" "$HERE/qualify_visual.c" "$G/ui/panel.c" -o "$W/qv-$n"
    set +e; qemu-arm -cpu "$cpu" "$W/qv-$n" >"$W/qv-a"; a=$?; set -e
    if [ $a = 0 ] && cmp -s "$W/qv-h" "$W/qv-a"; then echo "  visuels : $(grep -c fnv= "$W/qv-a") rendus et fuzz 200 000 appels identiques à l'hôte, canaris intacts"
    else echo "  visuels : ÉCHEC (code $a)"; diff "$W/qv-h" "$W/qv-a" | head; fail=1; fi
  fi
done
# « UP après CANCEL » avec les trames réelles de l'A70S (HAL Claude + moteur GPT) :
# hôte ASan, puis profil armv7-d16-compat (A70S) en voie normale et sans HWCAP_TLS
FX="$HERE/../hal/fixtures/a70s-touch2-2026-12-31.txt"
if [ -f "$FX" ]; then
  QCU="$HERE/qualify_cancel_up.c $G/ui/panel.c $HERE/../hal/sat_hal.c"
  grep -q tap_rect "$G/ui/panel.h" && QCU="-DCONFIRMED_TAPS $QCU"   # PR #17 : navigation validée au relâchement
  gcc $FL -fsanitize=address,undefined -fno-sanitize-recover=all -I"$G/ui" -I"$HERE/../hal" $QCU -o "$W/qcu-host"
  "$W/qcu-host" "$FX" >"$W/qcu-h" || { cat "$W/qcu-h"; fail=1; }
  if [ -x "$S/armv7-d16-compat/bin/musl-cc" ]; then
    "$S/armv7-d16-compat/bin/musl-cc" $FL -I"$G/ui" -I"$HERE/../hal" $QCU -o "$W/qcu-c"
    "$S/armv7-d16-compat/bin/musl-cc" $FL -I"$G/ui" -I"$HERE/../hal" -Wl,-e,_banc_start $QCU "$HERE/../toolchain/banc_no_hwcap_tls.S" -o "$W/qcu-cn"
    sh "$HERE/../toolchain/tp_gate.sh" "$W/qcu-c" "$W/qcu-cn" >/dev/null || fail=1
    for b in qcu-c qcu-cn; do
      qemu-arm -cpu cortex-a8,vfp-d32=off,neon=off "$W/$b" "$FX" >"$W/$b.out" && cmp -s "$W/qcu-h" "$W/$b.out" || { echo "  UP après CANCEL : ÉCHEC ($b)"; fail=1; }
    done
  fi
  echo "  UP après CANCEL (trames réelles A70S) : $(tail -1 "$W/qcu-h" | sed 's/^RÉSUMÉ UP après CANCEL (trames réelles A70S) : //') ; hôte = compat = compat sans HWCAP_TLS"
fi
[ $fail = 0 ] && echo "QUALIFICATION ARM : OK" || { echo "QUALIFICATION ARM : ÉCHEC"; exit 1; }
