#!/bin/sh
# tp_gate.sh BINAIRE… — profil armv7-d16-compat (Claude, 30/12/2026).
# Refuse tout binaire qui lit TPIDRURO (mrc p15,0,rX,c13,c0,3) ailleurs que dans
# les deux fonctions de musl qui le font sciemment (__a_gettp_cp15, voie choisie
# seulement si le registre est vérifié ; __set_thread_area, la vérification).
set -eu
st=0
for b in "$@"; do
  bad=$(arm-linux-gnueabihf-objdump -d "$b" | awk '/^[0-9a-f]+ <.*>:$/{f=$2} /mrc\t15, 0, r[0-9]+, cr13, cr0, \{3\}/{print f}' \
        | grep -v -e '^<__a_gettp_cp15>:$' -e '^<__set_thread_area>:$' | sort -u | tr '\n' ' ')
  if [ -n "$bad" ]; then echo "ÉCHEC tp_gate $b : lecture directe de TPIDRURO dans $bad"; st=1
  else echo "OK   tp_gate $b : TPIDRURO lu seulement par musl (voie vérifiée)"; fi
done
exit $st
