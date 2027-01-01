#!/bin/sh
# Supervision PID 1 → sat-demo → mire (revue GPT 7893973211) — Claude, 20/12/2026.
# sat-init (--dry-run --supervise-test) lance RÉELLEMENT sat-demo sous QEMU sur un
# framebuffer simulé et une FIFO tactile ; scénario MT B terminé doigt POSÉ sur
# le bouton PTT, puis :
#   A. l'écrivain de la FIFO disparaît (POLLHUP)  → sat-demo code 4, appui 0, mire
#   B. arrêt demandé (--seconds) doigt posé        → code 0, et pourtant mire
#   C. sat-demo absent                              → code 127, mire
# Usage : test_supervision.sh PROFIL OUTDIR_DE_BUILD   (après build.sh)
set -eu
P=$1; O=$2; HERE=$(cd "$(dirname "$0")" && pwd)
case $P in armv7-d16|armv7-d16-compat) CPU="cortex-a9,vfp-d32=off,neon=off";; armv5te) CPU="arm926,vfp=off";; *) exit 2;; esac
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
python3 "$HERE/../demo/make_events.py" --event-size 16 "$W/ev.bin"
INIT="qemu-arm -cpu $CPU $O/sat-init-lab-$P"; DEMO="/usr/bin/qemu-arm -cpu $CPU $O/sat-demo-lab-$P"   # variantes de banc
mkdir "$W/r"; pass=0; fail=0
chk() { if grep -qE "$2" "$W/$1.log"; then echo "PASS $1 : $3"; pass=$((pass+1)); else echo "FAIL $1 : $3"; sed 's/^/    /' "$W/$1.log"; fail=$((fail+1)); fi; }
live() { # $1=nom $2=durée avant fermeture de l'écrivain  $3…=options sat-demo
  n=$1; d=$2; shift 2; rm -f "$W/fifo"; mkfifo "$W/fifo"
  $INIT --dry-run "$W/r" --supervise-test $DEMO --sim-fb 800x480:16:0 --input "$W/fifo" --out "$W/$n.ppm" --demo-data "$@" >"$W/$n.log" 2>&1 &
  pid=$!; sleep 1
  exec 3>"$W/fifo"; cat "$W/ev.bin" >&3; sleep "$d"; exec 3>&-
  wait $pid; }
live A 2
chk A "tactile perdu \(poll" "POLLHUP détecté"
chk A "page finale 1 appui 0 \(périphérique perdu\)" "page Parler, appui PTT relâché par le moteur"
chk A "terminé \(code 4\)" "code 4"
chk A "cause : tactile perdu → mire de secours" "mire de secours prend le relais"
live B 4 --seconds 3
chk B "page finale 1 appui 1" "arrêt doigt posé (contrôle : l'appui est encore actif)"
chk B "terminé \(code 0\)" "code 0"
chk B "cause : arrêt → mire de secours" "mire même après un arrêt normal"
if cmp -s "$W/A.ppm" "$W/B.ppm"; then echo "FAIL dernière image A identique à l'image avec appui"; fail=$((fail+1))
else echo "PASS dernière image après perte ≠ image avec appui PTT"; pass=$((pass+1)); fi
$INIT --dry-run "$W/r" --supervise-test /nonexistent >"$W/C.log" 2>&1
chk C "code 127\).*|sat-demo absent → mire" "sat-demo absent → mire"
echo "RÉSUMÉ supervision ($P) : $pass/$((pass+fail))"
[ $fail -eq 0 ]
