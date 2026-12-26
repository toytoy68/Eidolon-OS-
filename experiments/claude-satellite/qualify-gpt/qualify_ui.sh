#!/bin/bash
# Requalification ARM du moteur graphique et du cœur EDL1 de GPT (Claude, 20/12/2026).
# Visuels (PR #7) : qualify_visual.c si le moteur expose panel_visual_attach.
# Usage : qualify_ui.sh SYSROOTS GPT_DIR     (GPT_DIR = experiments/gpt-satellite d'une extraction)
# Pour ARMv5TE (arm926, sans VFP) et Tegra 2 (cortex-a9, VFPv3-D16, sans NEON) :
#  - tests C de GPT (test_panel, test_sat_net) : code 0 et sortie identique à l'hôte ;
#  - preview : 56 rendus (2 tailles × 7 pages × échantillon × appui/clavier), octets identiques à l'hôte ;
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
bld gcc host
echo "hôte : $("$W/sz-host")"
fail=0
for spec in "armv5te:arm926,vfp=off:armv5te" "armv7-d16:cortex-a9,vfp-d32=off,neon=off:tegra2"; do
  n=${spec%%:*}; r=${spec#*:}; cpu=${r%:*}; prof=${r#*:}
  bld "$S/$n/bin/musl-cc" "$n"
  for b in prev tp tsn; do
    if [ $n = armv5te ]; then $GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/$b-$n" >"$W/g" 2>&1 || { cat "$W/g"; fail=1; }
    else $GATE --profile $prof "$W/$b-$n" >"$W/g" 2>&1 || { cat "$W/g"; fail=1; }; fi
  done
  echo "$n : $(qemu-arm -cpu "$cpu" "$W/sz-$n") ; isa_gate OK"
  for t in tp tsn; do
    set +e; "$W/$t-host" >"$W/$t-h" 2>&1; h=$?; qemu-arm -cpu "$cpu" "$W/$t-$n" >"$W/$t-a" 2>&1; a=$?; set -e
    if [ $h = 0 ] && [ $a = 0 ] && cmp -s "$W/$t-h" "$W/$t-a"; then echo "  $t : code 0, sortie identique à l'hôte ($(tail -1 "$W/$t-a"))"
    else echo "  $t : ÉCHEC (codes $h/$a)"; diff "$W/$t-h" "$W/$t-a" | head; fail=1; fi
  done
  k=0; d=0; rr=0
  for sz in "800 480" "1280 800"; do for p in 0 1 2 3 4 5 6; do for sm in 0 1; do for pr in 0 1; do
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
[ $fail = 0 ] && echo "QUALIFICATION ARM : OK" || { echo "QUALIFICATION ARM : ÉCHEC"; exit 1; }
