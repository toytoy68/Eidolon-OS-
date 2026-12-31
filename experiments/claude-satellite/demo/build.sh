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
  python3 "$HERE/make_events.py" --event-size 24 --scenario veille-ptt "$OUT/evp24.bin" >/dev/null
  python3 "$HERE/make_events.py" --event-size 16 --scenario veille-ptt "$OUT/evp16.bin" >/dev/null
  "$OUT/sat-demo-host" --power --lab-fail-wake 10 --demo-data --sim-fb 800x480:16:0 --events "$OUT/evp24.bin" --out "$OUT/host-vptt.ppm" --clock "2026-12-20 20:42:17" 2>"$OUT/host-vptt.log"
  qemu-arm -cpu arm926,vfp=off "$OUT/sat-demo-armv5te" --power --lab-fail-wake 10 --demo-data --sim-fb 800x480:16:0 --events "$OUT/evp16.bin" \
    --out "$OUT/v5-vptt.ppm" --clock "2026-12-20 20:42:17" 2>"$OUT/v5-vptt.log"
  for l in host v5; do L="$OUT/$l-vptt.log"
    [ "$(grep -c 'présentation forcée en échec' "$L")" = 10 ] && grep -q "phase 2, luminosité 0 %" "$L" \
      && grep -q "2 appui(s) de réveil avalé(s)" "$L" && grep -q "appuis armés pendant l'essai : 1" "$L" \
      && grep -q "page finale 1 appui 1" "$L" && ! grep -q "arrêt sur erreur" "$L" || { echo "ÉCHEC réveil avec présentation en échec ($l)"; cat "$L"; exit 1; }
    # aucune lumière tant que les 10 présentations échouent : la luminosité ne remonte qu'après
    awk '/écran : phase 2/{off=1} off&&/présentation forcée/{f++} off&&/luminosité 70 %/{if(f<10){print "lumière trop tôt"; exit 1}}' "$L" || exit 1
  done
  cmp -s "$OUT/host-vptt.ppm" "$OUT/v5-vptt.ppm" || { echo "ÉCHEC réveil avec présentation en échec : images différentes"; exit 1; }
  echo "OK   réveil avec 10 présentations en échec : lumière seulement après une image transmise, 2e appui PTT avalé, 3e appui = PTT ; hôte = ARMv5TE"
  # même scénario + 3 s sans contact : les présentations échouent durablement
  python3 -c "import struct,sys; sys.stdout.buffer.write(open(sys.argv[1],'rb').read()+struct.pack('<QQHHi',0,0,0,0,0)*600)" "$OUT/evp24.bin" >"$OUT/evf24.bin"
  rcf=0; "$OUT/sat-demo-host" --power --lab-fail-wake 1000 --demo-data --sim-fb 800x480:16:0 --events "$OUT/evf24.bin" --out "$OUT/host-vfail.ppm" --clock "2026-12-20 20:42:17" 2>"$OUT/host-vfail.log" || rcf=$?
  [ $rcf = 5 ] && grep -q "arrêt sur erreur 5 (nettoyage fait)" "$OUT/host-vfail.log" && grep -q "appuis armés pendant l'essai : 0" "$OUT/host-vfail.log" \
    || { echo "ÉCHEC présentation durablement en échec (code $rcf)"; cat "$OUT/host-vfail.log"; exit 1; }
  echo "OK   présentation durablement en échec : arrêt code 5 après 2 s, nettoyage, aucun PTT"
  echo "OK   politique d'écran : même scénario, même image, luminosité du profil de la pièce (70 % Salon puis 75 % Cuisine choisie par le scénario), aucun appui avalé ; hôte = ARMv5TE = ARMv7"
fi
# profil armv7-d16-compat (Archos A70S, 2.6.29 : TPIDRURO non entretenu) : même scénario
# sur la géométrie A70S (800×480, 32 bits ARGB, sans rotation), voie kuser exercée par
# l'entrée de banc sans HWCAP_TLS ; image identique à l'hôte ; garde tp_gate
if [ -x "$S/armv7-d16-compat/bin/musl-cc" ]; then
  C="$S/armv7-d16-compat/bin/musl-cc"; BN="$HERE/../toolchain/banc_no_hwcap_tls.S"
  $C $CF -DSAT_LAB -isystem "$OUT/uapi-armv7-d16" $SRC -o "$OUT/sat-demo-armv7-d16-compat"
  $C $CF -DSAT_LAB -isystem "$OUT/uapi-armv7-d16" -Wl,-e,_banc_start $SRC "$BN" -o "$OUT/sat-demo-compat-notls"
  sh "$HERE/../toolchain/tp_gate.sh" "$OUT/sat-demo-armv7-d16-compat" "$OUT/sat-demo-compat-notls"
  $GATE --profile tegra2 "$OUT/sat-demo-armv7-d16-compat"
  "$OUT/sat-demo-host" --sim-fb 800x480:32:0 --events "$OUT/ev24.bin" --out "$OUT/host-a70s.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/host-a70s.log"
  for b in sat-demo-armv7-d16-compat sat-demo-compat-notls; do
    qemu-arm -cpu cortex-a8,vfp-d32=off,neon=off "$OUT/$b" --sim-fb 800x480:32:0 --events "$OUT/ev16.bin" \
      --out "$OUT/$b.ppm" --demo-data --clock "2026-12-20 20:42:17" 2>"$OUT/$b.log"
    grep -q "page finale 1" "$OUT/$b.log" && cmp -s "$OUT/host-a70s.ppm" "$OUT/$b.ppm" || { echo "ÉCHEC compat $b"; cat "$OUT/$b.log"; exit 1; }
  done
  echo "OK   profil compat (A70S 800×480 32 bits) : scénario tactile → page Parler, image identique à l'hôte, avec et sans HWCAP_TLS ; tp_gate et isa_gate OK"
fi
# sauvegarde des préférences par sat-prefsd (PR #12+) : binaire de BANC hôte seulement,
# les binaires ARM embarqués ne contiennent ni le client ni le travailleur
PR="$UI/../prefs"; PD="$HERE/../prefsd"
if [ -f "$PR/panel_prefs.c" ] && [ -n "$PW" ]; then
  SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
  API=""; ST_DEAD=3; if grep -q panel_prefs_worker_init "$PR/panel_prefs.h"; then API="-DSAT_PREFS_GPT_API"; ST_DEAD=11; fi   # PR #17 : PREFS_UNAVAILABLE
  cc $CF -I"$PR" $SAN "$PD/sat_prefsd.c" "$PR/panel_prefs.c" "$PR/panel_prefs_linux.c" "$UI/panel.c" -o "$OUT/sat-prefsd-host"
  cc $CF -I"$PR" -I"$PD" -DSAT_LAB -DSAT_PREFS $API $SAN $SRC "$PD/sat_prefs_client.c" "$PR/panel_prefs.c" -o "$OUT/sat-demo-prefs-host"
  for b in sat-demo-armv5te sat-demo-armv7-d16; do
    ! grep -aq -e "prefs-worker" -e "sat-prefs" "$OUT/$b" || { echo "ÉCHEC : client de préférences dans $b"; exit 1; }; done
  python3 "$HERE/make_events.py" --event-size 24 --scenario prefs "$OUT/evs24.bin" >/dev/null
  D=$(mktemp -d /tmp/sat-prefs-XXXXXX); chmod 700 "$D"
  "$OUT/sat-demo-prefs-host" --power --demo-data --sim-fb 800x480:16:0 --events "$OUT/evs24.bin" --out "$OUT/host-prefs1.ppm" \
    --prefs-worker "$OUT/sat-prefsd-host" --prefs-dir "$D" --clock "2026-12-20 20:42:17" 2>"$OUT/host-prefs1.log"
  L="$OUT/host-prefs1.log"
  grep -q "travailleur prêt : aucun fichier" "$L" && grep -q "préférences : statut 2, modifié 0" "$L" \
    && [ "$(stat -c '%s %a' "$D/panel-prefs.bin")" = "64 600" ] || { echo "ÉCHEC préférences : 1re vie"; cat "$L"; ls -la "$D"; exit 1; }
  # 2e vie (scénario veille, sans réglage) : rechargé, 60 % appliqué, aucune réécriture
  I1=$(stat -c %i "$D/panel-prefs.bin"); S1=$(sha256sum <"$D/panel-prefs.bin")
  "$OUT/sat-demo-prefs-host" --power --demo-data --sim-fb 800x480:16:0 --events "$OUT/evv24.bin" --out "$OUT/host-prefs2.ppm" \
    --prefs-worker "$OUT/sat-prefsd-host" --prefs-dir "$D" --clock "2026-12-20 20:42:17" 2>"$OUT/host-prefs2.log"
  L2="$OUT/host-prefs2.log"
  grep -q "travailleur prêt : chargé" "$L2" && grep -q "phase 0, luminosité 60 %" "$L2" && grep -q "statut 2, modifié 0, 0 acquittement" "$L2" \
    && [ "$(stat -c %i "$D/panel-prefs.bin")" = "$I1" ] && [ "$(sha256sum <"$D/panel-prefs.bin")" = "$S1" ] \
    || { echo "ÉCHEC préférences : 2e vie"; cat "$L2"; exit 1; }
  # travailleur absent : l'interface reste utilisable, rien n'est écrit
  E=$(mktemp -d /tmp/sat-prefs-XXXXXX); chmod 700 "$E"
  "$OUT/sat-demo-prefs-host" --power --demo-data --sim-fb 800x480:16:0 --events "$OUT/evs24.bin" --out "$OUT/host-prefs3.ppm" \
    --prefs-worker /nonexistent/sat-prefsd --prefs-dir "$E" --clock "2026-12-20 20:42:17" 2>"$OUT/host-prefs3.log"
  grep -q "statut $ST_DEAD, modifié 1" "$OUT/host-prefs3.log" && [ -z "$(ls -A "$E")" ] || { echo "ÉCHEC préférences : travailleur absent"; cat "$OUT/host-prefs3.log"; exit 1; }
  rm -rf "$D" "$E"
  echo "OK   préférences (banc hôte) : réglage écran enregistré par sat-prefsd (64 o, 0600), rechargé à la vie suivante sans réécriture ; travailleur absent = interface utilisable, statut erreur, rien écrit ; absent des binaires ARM"
fi
ls -l "$OUT"/sat-demo-armv5te "$OUT"/sat-demo-armv7-d16; sha256sum "$OUT"/sat-demo-armv5te "$OUT"/sat-demo-armv7-d16
