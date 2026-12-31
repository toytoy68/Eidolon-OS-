#!/bin/sh
# Tests du travailleur sat-prefsd et du client (Claude, 27/12/2026).
# Usage : test.sh SYSROOTS GPT_SATELLITE   (GPT_SATELLITE = experiments/gpt-satellite de la PR #12+)
# Hôte ASan/UBSan, puis ARMv5TE et ARMv7-D16 musl sous QEMU (le travailleur ARM est
# lancé par un petit script qemu-arm, comme pour sat-netd). Rien n'est copié de GPT.
set -eu
[ $# -eq 2 ] || { echo "usage: $0 SYSROOTS GPT_SATELLITE" >&2; exit 2; }
S=$1; G=$2; HERE=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d /tmp/prefsd-test-XXXXXX)
CF="-O2 -std=c99 -Wall -Wextra -Wpedantic -Werror -I$G/ui -I$G/prefs -I$HERE"
# PR #17+ : états et messages par le module de GPT (panel_prefs_worker_*)
API=""; if grep -q panel_prefs_worker_init "$G/prefs/panel_prefs.h"; then API="-DSAT_PREFS_GPT_API"; echo "client : états du module de GPT (panel_prefs_worker_*)"; fi
WK="$HERE/sat_prefsd.c $G/prefs/panel_prefs.c $G/prefs/panel_prefs_linux.c $G/ui/panel.c"
TS="$HERE/test_prefsd.c $HERE/sat_prefs_client.c $G/prefs/panel_prefs.c $G/ui/panel.c"
SAN="-g -fsanitize=address,undefined -fno-sanitize-recover=all"
cc $CF $SAN $WK -o "$W/sat-prefsd-host"
cc $CF $API $SAN $TS -o "$W/test-prefsd-host"
"$W/test-prefsd-host" "$W/sat-prefsd-host" 2>"$W/host.err" | tee "$W/host.log" | tail -1
grep -q "RÉSUMÉ" "$W/host.log" || { echo "ÉCHEC hôte"; cat "$W/host.err"; exit 1; }
# usage refusé : dossier relatif, quota nul
for a in "--dir rel" "--dir /tmp --quota 0" "--dir /tmp --window-ms 5"; do
  rc=0; "$W/sat-prefsd-host" $a 3</dev/null 4>/dev/null 2>/dev/null || rc=$?
  [ $rc = 2 ] || { echo "ÉCHEC usage « $a » accepté (code $rc)"; exit 1; }; done
echo "OK   usage : dossier relatif, quota nul et fenêtre trop courte refusés"
for prof in armv5te:arm926,vfp=off armv7-d16:cortex-a9,vfp-d32=off,neon=off; do
  n=${prof%%:*}; cpu=${prof#*:}
  "$S/$n/bin/musl-cc" $CF -static $WK -o "$W/sat-prefsd-$n"
  "$S/$n/bin/musl-cc" $CF $API -static $TS -o "$W/test-prefsd-$n"
  printf '#!/bin/sh\nexec qemu-arm -cpu %s %s/sat-prefsd-%s "$@"\n' "$cpu" "$W" "$n" >"$W/wk-$n.sh"; chmod +x "$W/wk-$n.sh"
  timeout 300 qemu-arm -cpu "$cpu" "$W/test-prefsd-$n" "$W/wk-$n.sh" 2>"$W/$n.err" >"$W/$n.log" || { echo "ÉCHEC $n"; cat "$W/$n.log" "$W/$n.err"; exit 1; }
  echo "$n : $(grep RÉSUMÉ "$W/$n.log")"
done
python3 "$HERE/../neon-gate/isa_gate.py" --profile tegra2 "$W/sat-prefsd-armv7-d16" >/dev/null && echo "OK   isa_gate ARMv7-D16 (sans NEON)"
sha256sum "$W"/sat-prefsd-armv5te "$W"/sat-prefsd-armv7-d16
rm -rf "$W"
