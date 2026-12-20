#!/bin/sh
# Injection d'échec dans chaque garde de build.sh (revue GPT) : la construction
# doit échouer (code ≠ 0) et ne jamais afficher « CONSTRUCTION OK ».
# Usage : test_build_failclosed.sh PROFIL SYSROOTS UI_DIR      — Claude, 20/12/2026
set -u
HERE=$(cd "$(dirname "$0")" && pwd); pass=0; fail=0
for f in repro r10 gate dryrun embarque negatifs; do
  W=$(mktemp -d)
  SAT_FAULT=$f sh "$HERE/build.sh" "$1" "$2" "$3" "$W" >"$W/out" 2>&1; rc=$?
  if [ $rc -ne 0 ] && ! grep -q "CONSTRUCTION OK" "$W/out"; then
    echo "PASS échec injecté « $f » → code $rc ($(grep -m1 'ÉCHEC garde' "$W/out"))"; pass=$((pass+1))
  else echo "FAIL échec injecté « $f » non propagé (code $rc)"; fail=$((fail+1)); fi
  rm -rf "$W"
done
echo "RÉSUMÉ fail-closed : $pass/$((pass+fail))"
[ $fail -eq 0 ]
