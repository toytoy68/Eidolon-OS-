#!/bin/sh
# Banc du profil armv7-d16-compat (Claude, 30/12/2026). Usage : test.sh SYSROOTS
# Attendu : profil normal → voie cp15 ; compat sans HWCAP_TLS → voie kuser ; errno,
# __thread et deux fils corrects dans les quatre cas ; aucune instruction NEON ;
# aucune lecture directe de TPIDRURO hors musl en compat (QEMU entretient toujours
# le registre : seule cette garde statique attrape une lecture en ligne).
set -eu
S=$1; HERE=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
Q="qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off"; T="$HERE/test_tp_compat.c"
for p in armv7-d16 armv7-d16-compat; do
  "$S/$p/bin/musl-cc" -O2 -Wall -Werror -o "$W/n-$p" "$T"
  "$S/$p/bin/musl-cc" -O2 -Wall -Werror -Wl,-e,_banc_start -o "$W/s-$p" "$T" "$HERE/banc_no_hwcap_tls.S"
  for v in n s; do
    out=$($Q "$W/$v-$p") || { echo "ÉCHEC $p/$v : $out"; exit 1; }
    want=cp15; [ $p = armv7-d16-compat ] && [ $v = s ] && want=kuser
    case "$out" in *"voie=$want errno_tls_fils=OK"*) echo "OK   $p $( [ $v = s ] && echo 'sans HWCAP_TLS' || echo normal) : $out" ;;
      *) echo "ÉCHEC $p/$v : $out (voie attendue $want)"; exit 1 ;; esac
  done
  python3 "$HERE/../neon-gate/isa_gate.py" --profile tegra2 "$W/n-$p" >/dev/null
done
echo "OK   isa_gate tegra2 (sans NEON) sur les deux profils"
# garde statique : en compat, aucune lecture directe de TPIDRURO hors musl
sh "$HERE/tp_gate.sh" "$W/n-armv7-d16-compat" "$W/s-armv7-d16-compat"
# contrôle négatif : le profil normal en contient (variables __thread lues en ligne)
if sh "$HERE/tp_gate.sh" "$W/n-armv7-d16" >/dev/null; then echo "ÉCHEC : tp_gate ne détecte pas le profil normal"; exit 1; fi
echo "OK   tp_gate détecte bien les lectures directes du profil normal (contrôle négatif)"
