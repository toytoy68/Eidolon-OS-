#!/bin/sh
# Intégration interface ↔ travailleur réseau (lot 6) — Claude, 20/12/2026.
# Usage : test.sh SYSROOTS MBEDTLS_BUILD_PREFIX GPT_NET_DIR GPT_UI_DIR [PROFILS]
#   GPT_NET_DIR : experiments/gpt-satellite (branche gpt/satellite-network-v1) : net/, relay/
#   GPT_UI_DIR  : ui/ du moteur graphique (branche gpt/satellite-simulator-v0)
# Laboratoire : loopback, CA/clés TEMPORAIRES, relais Python de GPT, données
# synthétiques ; aucun réseau réel, aucun micro/caméra, aucune clé commise.
# Chaque scénario : sat-demo sous QEMU (framebuffer simulé, FIFO tactile qui
# rejoue un parcours pendant l'essai), travailleur sous QEMU. Mesure : durée
# MAX d'une itération de la boucle UI et retard de réveil MAX.
set -eu
[ $# -ge 4 ] || { echo "usage: $0 SYSROOTS MBEDTLS_PREFIX GPT_NET_DIR GPT_UI_DIR [PROFILS]" >&2; exit 2; }
S=$1; MB=$2; G=$3; UI=$4; PROFILS=${5:-"armv5te armv7-d16"}
HERE=$(cd "$(dirname "$0")" && pwd); X="$HERE/.."; GATE="python3 $X/neon-gate/isa_gate.py"
W=$(mktemp -d); PIDS=""; TS=""
trap 'for p in $PIDS; do kill $p 2>/dev/null || true; done; rm -rf "$W"' EXIT
# borne globale du banc (revue GPT) : aucun blocage possible au-delà
MAXS=${MAXS:-2400}; ( sleep "$MAXS"; echo "ÉCHEC : banc au-delà de $MAXS s" >&2; kill -TERM $$ ) 2>/dev/null & PIDS="$PIDS $!"
LIMIT_MS=${LIMIT_MS:-150}     # borne de fluidité sous QEMU (itération max et retard max)
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
gate() { if "$@" >"$W/gate.log" 2>&1; then tail -1 "$W/gate.log"; else echo "ÉCHEC isa_gate :"; cat "$W/gate.log"; exit 1; fi; }

for n in $PROFILS; do
  case $n in armv5te) T=arm-linux-gnueabi; CPU="arm926,vfp=off";; armv7-d16|armv7-d16-compat) T=arm-linux-gnueabihf; CPU="cortex-a9,vfp-d32=off,neon=off";; esac
  # compat : mêmes archives mbedTLS ARMv7 (aucun TLS du compilateur : vérifié par tp_gate ci-dessous)
  B="$MB${n%-compat}"; U="$W/uapi-$n"; mkdir -p "$U"; for d in linux asm asm-generic drm; do cp -r "/usr/$T/include/$d" "$U/"; done
  CF="-Os -std=c99 -Wall -Wextra -Werror -isystem $U -ffunction-sections -fdata-sections -Wl,--gc-sections"
  CC="$S/$n/bin/musl-cc"
  NETD_SRC="$HERE/sat_netd.c $G/net/sat_net.c $UI/panel.c $B/library/libmbedtls.a $B/library/libmbedx509.a $B/library/libmbedcrypto.a"
  # shellcheck disable=SC2086
  $CC $CF -DMBEDTLS_PLATFORM_MEMORY -I"$B/include" -I"$G/net" -I"$UI" -I"$HERE" $NETD_SRC -o "$W/sat-netd-$n"
  # shellcheck disable=SC2086
  $CC $CF -DMBEDTLS_PLATFORM_MEMORY -DSAT_NETD_LAB_DEV_RANDOM_ENV -I"$B/include" -I"$G/net" -I"$UI" -I"$HERE" $NETD_SRC -o "$W/sat-netd-lab-$n"
  # shellcheck disable=SC2086
  $CC $CF -DMBEDTLS_PLATFORM_MEMORY -DSAT_TIME_FLOOR=4102444800LL -I"$B/include" -I"$G/net" -I"$UI" -I"$HERE" $NETD_SRC -o "$W/sat-netd-future-$n"
  $CC $CF -DSAT_DEMO_NET -DSAT_LAB -I"$UI" -I"$X/hal" -I"$G/net" -I"$HERE" "$UI/panel.c" "$X/hal/sat_hal.c" "$X/hal/sat_hal_linux.c" "$X/hal/sat_hal_drm.c" \
    "$G/net/sat_net.c" "$HERE/sat_netui.c" "$X/demo/sat_demo.c" -o "$W/sat-demo-net-$n"
  if strings "$W/sat-netd-$n" | grep -q SAT_NETD_LAB_DEV_RANDOM; then echo "ÉCHEC : porte de banc dans sat-netd"; exit 1; fi
  if [ $n = armv7-d16-compat ]; then
    sh "$X/toolchain/tp_gate.sh" "$W/sat-netd-$n" "$W/sat-netd-lab-$n" "$W/sat-netd-future-$n" "$W/sat-demo-net-$n" >"$W/tp.log" 2>&1 \
      && tail -1 "$W/tp.log" || { echo "ÉCHEC tp_gate :"; cat "$W/tp.log"; exit 1; }
  fi
  for b in sat-netd sat-demo-net; do
    if [ $n = armv5te ]; then gate $GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/$b-$n"
    else gate $GATE --profile tegra2 "$W/$b-$n"; fi
  done
  # tests déterministes du superviseur (SIGPIPE, AUTH_OK tardif, fcntl, pipe2, récolte)
  $CC -std=c99 -O2 -Wall -Wextra -Werror -I"$G/net" -I"$UI" -I"$HERE" "$HERE/test_netui.c" "$G/net/sat_net.c" "$UI/panel.c" \
    -Wl,--wrap=fcntl,--wrap=pipe2 -o "$W/test-netui-$n"
  printf '#!/bin/sh\nexec qemu-arm -cpu %s %s/test-netui-%s "$@"\n' "$CPU" "$W" "$n" >"$W/tnuw-$n.sh"; chmod +x "$W/tnuw-$n.sh"
  if TNU_WORKER="$W/tnuw-$n.sh" timeout 120 qemu-arm -cpu "$CPU" "$W/test-netui-$n" >"$W/tnu.log" 2>&1; then echo "$n : $(grep RÉSUMÉ "$W/tnu.log")"
  else echo "ÉCHEC test_netui ($n)"; cat "$W/tnu.log"; exit 1; fi
  for v in "" -lab -future; do printf '#!/bin/sh\nexec qemu-arm -cpu %s %s/sat-netd%s-%s "$@"\n' "$CPU" "$W" "$v" "$n" >"$W/netd$v-$n.sh"; chmod +x "$W/netd$v-$n.sh"; done
  printf '#!/bin/sh\nexec env SAT_NETD_LAB_DEV_RANDOM=%s/random.fifo python3 %s/../tls/enosys_getrandom.py qemu-arm -cpu %s %s/sat-netd-lab-%s "$@"\n' \
    "$W" "$HERE" "$CPU" "$W" "$n" >"$W/netd-blocked-$n.sh"; chmod +x "$W/netd-blocked-$n.sh"
done
for m in mute die badtype short flood session unsolicited padding badframe stall; do
  printf '#!/bin/sh\nexec python3 %s/fake_worker.py %s "$@"\n' "$HERE" "$m" >"$W/fake-$m.sh"; chmod +x "$W/fake-$m.sh"; done
ls -l "$W"/sat-netd-armv5te "$W"/sat-demo-net-armv5te 2>/dev/null | awk '{print $5, $9}' || true

cd "$W"; mkfifo random.fifo
o() { openssl "$@" 2>/dev/null; }
o req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 2 -subj "/CN=Eidolon isolated lab CA" \
  -keyout ca.key -out ca.crt -addext basicConstraints=critical,CA:TRUE -addext keyUsage=critical,keyCertSign,cRLSign
cert() { o req -new -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -subj "/CN=$1" -keyout "$1.key" -out "$1.csr"
  printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=%s\n%s' "$2" "$3" >"$1.ext"
  o x509 -req -in "$1.csr" -CA ca.crt -CAkey ca.key -CAcreateserial -days 2 -extfile "$1.ext" -out "$1.crt"; }
cert eidolon-pi-lab serverAuth "subjectAltName=DNS:eidolon-pi-lab
"
cert tablet-lab clientAuth ""
ALLOW=$(openssl x509 -in tablet-lab.crt -outform DER | sha256sum | cut -d' ' -f1)
PIN=$(openssl x509 -in eidolon-pi-lab.crt -pubkey -noout | openssl pkey -pubin -outform DER | sha256sum | cut -d' ' -f1)
EMPTY=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
for v in "$ALLOW" "$PIN"; do [ ${#v} -eq 64 ] && [ "$v" != "$EMPTY" ] || { echo "ÉCHEC : empreinte de labo"; exit 1; }; done
freeport() { python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1])'; }
relay() { rport=$1; shift; python3 "$G/relay/pi_relay.py" --port "$rport" "$@" --ca ca.crt --cert eidolon-pi-lab.crt --key eidolon-pi-lab.key \
  --allow-client-sha256 "$ALLOW" >"relay-$rport.out" 2>&1 & RP=$!; PIDS="$PIDS $RP"
  for i in $(seq 50); do grep -q "EDL1 LAB TLS" "relay-$rport.out" 2>/dev/null && return 0; sleep 0.1; done; echo "relais non démarré"; cat "relay-$rport.out"; exit 1; }
PORT=$(freeport); relay "$PORT"; RELAY=$RP
# serveurs défaillants : muet après accept ; TLS mTLS complet puis muet
MUTE=$(freeport); STALL=$(freeport); CLOSED=$(freeport)
python3 - "$MUTE" "$STALL" "$W" >srv.out 2>&1 <<'PY' & PIDS="$PIDS $!"
import socket, ssl, sys, threading, time
mute, stall, w = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
def listen(p):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", p)); s.listen(8); return s
def keep(c): time.sleep(120)
def mute_srv(s):
    while True:
        c, _ = s.accept(); threading.Thread(target=keep, args=(c,), daemon=True).start()
def stall_srv(s):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(f"{w}/eidolon-pi-lab.crt", f"{w}/eidolon-pi-lab.key")
    ctx.verify_mode = ssl.CERT_REQUIRED; ctx.load_verify_locations(f"{w}/ca.crt")
    def one(c):
        try: t = ctx.wrap_socket(c, server_side=True); time.sleep(120)
        except Exception: c.close()
    while True:
        c, _ = s.accept(); threading.Thread(target=one, args=(c,), daemon=True).start()
a, b = listen(mute), listen(stall)
threading.Thread(target=mute_srv, args=(a,), daemon=True).start()
threading.Thread(target=stall_srv, args=(b,), daemon=True).start()
print("prêt", flush=True); threading.Event().wait()
PY
for i in $(seq 50); do grep -q prêt srv.out 2>/dev/null && break; sleep 0.1; done

pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass+1)); }
ko() { echo "FAIL $1"; sed 's/^/      /' "$2" | tail -40; fail=$((fail+1)); }
# run NOM PROFIL DURÉE PORT WORKER [options sat-demo] : parcours tactile rejoué pendant l'essai
run() { nm=$1; pr=$2; dur=$3; port=$4; wk=$5; shift 5
  case $pr in armv5te) cpu="arm926,vfp=off";; *) cpu="cortex-a9,vfp-d32=off,neon=off";; esac
  rm -f "tfifo"; mkfifo tfifo
  timeout -k 5 $((dur + 30)) ${TS:-} qemu-arm -cpu "$cpu" "./sat-demo-net-$pr" --sim-fb 800x480:16:0 --input tfifo --seconds "$dur" \
    --net 127.0.0.1 "$port" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN" --net-worker "$wk" "$@" >"$nm.log" 2>&1 & dp=$!
  # lecture-écriture : l'ouverture ne bloque jamais, même si sat-demo n'ouvre pas la FIFO
  sleep 1; exec 3<>tfifo
  python3 "$X/demo/make_events.py" --event-size 16 ev.bin >/dev/null
  sleep 1; [ -n "${NOEV:-}" ] || cat ev.bin >&3
  sleep $((dur - 1)); exec 3>&-
  set +e; wait $dp; rc=$?; set -e
  echo "  [$nm] $(grep -h 'boucle UI' "$nm.log" | sed 's/.*boucle UI : //')"
  echo "  [$nm] $(grep -h 'bilan' "$nm.log" | sed 's/.*bilan : //')"
}
# fluidité + invariants communs : code 0, page Parler atteinte, aucun appui armé, tous les travailleurs récoltés
common() { nm=$1; pg=${PAGE:-1}
  [ "$rc" = 0 ] || { ko "$nm : code $rc" "$nm.log"; return; }
  grep -q "page finale $pg appui 0" "$nm.log" || { ko "$nm : page finale ≠ $pg ou appui actif" "$nm.log"; return; }
  grep -q "appuis armés pendant l'essai : 0$" "$nm.log" || { ko "$nm : un appui a été armé pendant l'essai" "$nm.log"; return; }
  it=$(sed -n 's/.*max \([0-9.]*\) ms, >50.*/\1/p' "$nm.log"); lt=$(sed -n 's/.*retard de réveil max \([0-9.]*\) ms.*/\1/p' "$nm.log")
  # métriques obligatoires et numériques : une absence n'est jamais un succès (revue GPT)
  for v in "$it" "$lt"; do case $v in ''|*[!0-9.]*|*.*.*) ko "$nm : métrique de fluidité absente ou invalide (« $it » / « $lt »)" "$nm.log"; return;; esac; done
  awk -v a="$it" -v b="$lt" -v l="$LIMIT_MS" 'BEGIN{exit !(a+0 <= l && b+0 <= l)}' || { ko "$nm : fluidité (itération max $it ms, retard $lt ms > $LIMIT_MS)" "$nm.log"; return; }
  sp=$(sed -n 's/.*lancés \([0-9]*\),.*/\1/p' "$nm.log"); rp=$(sed -n 's/.*récoltés \([0-9]*\)\/.*/\1/p' "$nm.log")
  [ -n "$sp" ] && [ "$sp" = "$rp" ] || { ko "$nm : travailleurs non récoltés ($rp/$sp)" "$nm.log"; return; }
  ok "$nm : fluide (itération max $it ms, retard max $lt ms), parcours tactile OK, appui jamais armé, $rp/$sp récoltés"; }
want() { nm=$1; pat=$2; d=$3; if grep -qE "$pat" "$nm.log"; then ok "$nm : $d"; else ko "$nm : $d (motif « $pat » absent)" "$nm.log"; fi; }

ONLY=${ONLY:-tout}
{ [ "$ONLY" = chat ] || [ "$ONLY" = core ]; } || for n in $PROFILS; do
  run "$n-nominal" $n 8 "$PORT" "./netd-$n.sh"; common "$n-nominal"
  want "$n-nominal" "WELCOME : panneau connecté" "WELCOME après AUTH_OK"
  want "$n-nominal" "réseau : connecté 1, instantané 1, horloge 1" "instantané et horloge reçus"
  want "$n-nominal" "authentifiés 1, WELCOME 1, échecs 0" "une seule session, aucun échec"

  # relais tué puis relancé sur le même port : reconnexion, nouvelle session, nouvel instantané
  PR2=$(freeport); relay "$PR2"; R2=$RP
  ( sleep 4; kill $R2; sleep 1.5; python3 "$G/relay/pi_relay.py" --port "$PR2" --ca ca.crt --cert eidolon-pi-lab.crt --key eidolon-pi-lab.key \
      --allow-client-sha256 "$ALLOW" >"relay2-$n.out" 2>&1 ) & PIDS="$PIDS $!"
  run "$n-reconnexion" $n 12 "$PR2" "./netd-$n.sh"; common "$n-reconnexion"
  want "$n-reconnexion" "authentifiés [2-9], WELCOME [2-9]" "reconnexion authentifiée (≥ 2 sessions)"
  want "$n-reconnexion" "réseau : connecté 1, instantané 1, horloge 1" "état reconstruit après reconnexion"
  pkill -f "pi_relay.py --port $PR2" 2>/dev/null || true

  # un seul cœur hôte pour l'interface ET le travailleur (concurrence CPU pendant la poignée de main)
  TS="taskset -c 0"; run "$n-un-coeur" $n 8 "$PORT" "./netd-$n.sh"; TS=""; common "$n-un-coeur"
  want "$n-un-coeur" "réseau : connecté 1, instantané 1, horloge 1" "connexion complète sur un seul cœur"

  run "$n-poignee-muette" $n 7 "$MUTE" "./netd-$n.sh" --net-setup-ms 2500; common "$n-poignee-muette"
  want "$n-poignee-muette" "délai absolu dépassé" "pair muet à la poignée de main → arrêt borné par le travailleur"
  want "$n-poignee-muette" "WELCOME 0" "jamais connecté"

  run "$n-lecture-muette" $n 8 "$STALL" "./netd-$n.sh"; common "$n-lecture-muette"
  want "$n-lecture-muette" "authentifié \(TLS 1.3" "authentification réussie"
  want "$n-lecture-muette" "délai de requête dépassé" "pair muet en lecture → délai EDL1, arrêt"

  run "$n-refus" $n 6 "$CLOSED" "./netd-$n.sh"; common "$n-refus"
  want "$n-refus" "échec d'authentification" "connexion refusée → ERR, nouvel essai"

  run "$n-heure" $n 5 "$PORT" "./netd-future-$n.sh"; common "$n-heure"
  want "$n-heure" "heure système non plausible" "prévol horaire : refus avant toute crypto"

  run "$n-alea-bloque" $n 7 "$PORT" "./netd-blocked-$n.sh" --net-setup-ms 3000; common "$n-alea-bloque"
  want "$n-alea-bloque" "délai (d'authentification dépassé|absolu dépassé)" "aléa bloqué (getrandom ENOSYS + /dev/random muet) → arrêt borné"
done
# --- labo chat et visuels (PR #7 de GPT), données fictives, relais --chat-lab --visual-lab ---
VPORT=$(freeport); relay "$VPORT" --chat-lab --visual-lab
[ "$ONLY" = base ] || [ "$ONLY" = core ] || for n in $PROFILS; do
  for q in "courbe:Montre la courbe solaire:visuel 2 reçu" "histogramme:Montre l'histogramme des températures:visuel 2 reçu" \
           "image-rle:Montre une image de la maison:visuel 3 reçu" "image-raw:Montre une image détaillée:visuel 3 reçu"; do
    t=${q%%:*}; r=${q#*:}; txt=${r%%:*}; pat=${r#*:}
    NOEV=1; PAGE=6; run "$n-chat-$t" $n "${CHAT_S:-40}" "$VPORT" "./netd-$n.sh" --lab-chat "$txt"; common "$n-chat-$t"; NOEV=; PAGE=
    want "$n-chat-$t" "$pat" "visuel reçu via le travailleur ($(sed -n 's/.*visuel [23] reçu en \([0-9]*\) ms.*/\1 ms/p' "$n-chat-$t.log"))"
    want "$n-chat-$t" "réponse complète" "réponse complète, pixels et CRC acceptés"
    want "$n-chat-$t" "échecs 0" "aucun échec de transport"
  done
  # image MAXIMALE 320×240 RAW (3 658 fragments), relais de GPT avec lab_detail agrandi (relay_max.py)
  MX=$(freeport)
  python3 "$HERE/relay_max.py" "$G/relay" --port "$MX" --chat-lab --visual-lab --ca ca.crt --cert eidolon-pi-lab.crt --key eidolon-pi-lab.key \
    --allow-client-sha256 "$ALLOW" >"relay-max-$n.out" 2>&1 & RM=$!; PIDS="$PIDS $RM"
  for i in $(seq 50); do grep -q "EDL1 LAB TLS" "relay-max-$n.out" 2>/dev/null && break; sleep 0.1; done
  NOEV=1; PAGE=6; run "$n-chat-raw-max" $n "${MAX_S:-90}" "$MX" "./netd-$n.sh" --lab-chat "Montre une image détaillée"; common "$n-chat-raw-max"; NOEV=; PAGE=
  want "$n-chat-raw-max" "visuel 3 reçu en [0-9]+ ms \(320x240\)" "image 320×240 RAW reçue ($(sed -n 's/.*visuel 3 reçu en \([0-9]*\) ms.*/\1 ms/p' "$n-chat-raw-max.log"))"
  want "$n-chat-raw-max" "pixels 76800/76800" "76 800 pixels, CRC accepté"
  want "$n-chat-raw-max" "échecs 0" "aucun échec de transport"
  # perte PENDANT le transfert maximal : relais tué 0,7 s après la question, relancé 1,5 s plus tard
  # coupure au PREMIER FRAGMENT RASTER accepté (événement unique de sat-demo), pas seulement après la question
  ( for i in $(seq 1200); do grep -q "premier fragment accepté" "$n-chat-perte.log" 2>/dev/null && break; sleep 0.02; done
    grep -q "visuel 3 reçu" "$n-chat-perte.log" && echo "TROP TARD" >"cut-$n.flag"; kill $RM
    sleep 1.5; python3 "$HERE/relay_max.py" "$G/relay" --port "$MX" --chat-lab --visual-lab --ca ca.crt --cert eidolon-pi-lab.crt \
      --key eidolon-pi-lab.key --allow-client-sha256 "$ALLOW" >"relay-max2-$n.out" 2>&1 ) & PIDS="$PIDS $!"
  NOEV=1; PAGE=6; run "$n-chat-perte" $n "${MAX_S:-90}" "$MX" "./netd-$n.sh" --lab-chat "Montre une image détaillée" --lab-chat-replay-synthetic; common "$n-chat-perte"; NOEV=; PAGE=
  if [ -e "cut-$n.flag" ]; then ko "$n-chat-perte : la coupure est arrivée après la fin du transfert" "$n-chat-perte.log"; else ok "$n-chat-perte : coupure pendant le transfert"; fi
  want "$n-chat-perte" "relais fermé|erreur de transport|délai de requête" "perte détectée pendant le transfert"
  want "$n-chat-perte" "authentifiés [2-9]" "reconnexion après la perte"
  want "$n-chat-perte" "chargement 0," "aucun chargement d'image resté bloqué"
  pr=$(sed -n 's/.*perte : pixels \([0-9]*\)\/\([0-9]*\), chargement \([0-9]\), visuel \([0-9]\).*/\1 \2 \3 \4/p' "$n-chat-perte.log" | head -1)
  set -- $pr
  if [ $# -eq 4 ] && [ "$1" -gt 0 ] && [ "$1" -lt "$2" ] && [ "$3" = 0 ] && [ "$4" = 0 ]; then
    ok "$n-chat-perte : coupure EN PLEIN RASTER ($1/$2 pixels), chargement et visuel incomplet effacés"
  else ko "$n-chat-perte : état à la perte « $pr » (attendu 0 < reçus < total, chargement 0, visuel 0)" "$n-chat-perte.log"; fi
  want "$n-chat-perte" "rejeu SYNTHÉTIQUE explicite" "reprise par option explicite de banc synthétique"
  want "$n-chat-perte" "visuel 3 reçu en [0-9]+ ms \(320x240\)" "question reposée et image complète après reconnexion"
  pkill -f "relay_max.py $G/relay --port $MX" 2>/dev/null || true
done
# --- parcours CHAT vers le VRAI code de l'API Core (PR #8), Core éphémère, modèle simulé ---
if [ -n "${CORE_SRC:-}" ] && [ "$ONLY" != base ]; then
  for n in $PROFILS; do
    # nom:questions:réponse 1:bilan Store:sessions WELCOME attendues
    for q in "nominal:Bonjour:Core .labo.:conversations=1 tours=1 missions=0 types=ANSWER:1" \
             "multitour:Bonjour || Diagnostique le nas. || Merci:Core .labo.:conversations=1 tours=3 missions=0 types=ANSWER,PROPOSAL,:1" \
             "nas:Diagnostique le nas.:Aucune action ex..cut..e:conversations=1 tours=1 missions=0 types=PROPOSAL:1" \
             "patiente:Patiente un peu:Core .labo.:conversations=1 tours=1 missions=0:1" \
             "coupure:Coupure du tunnel || Bonjour:non confirm..e.*Reconnexion automatique:conversations=2 tours=2 missions=0:2" \
             "seize:Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour || Bonjour:Core .labo.:conversations=2 tours=17 missions=0:2"; do
      t=${q%%:*}; r=${q#*:}; txt=${r%%:*}; r=${r#*:}; ans=${r%%:*}; r=${r#*:}; bil=${r%%:*}; wel=${r#*:}
      mkdir -p "core-$n-$t"; cp ca.crt eidolon-pi-lab.crt eidolon-pi-lab.key "core-$n-$t/"
      python3 "$HERE/core_lab.py" "$CORE_SRC" "$G" "$W/core-$n-$t" tablet-lab.crt >"core-$n-$t.out" 2>"core-$n-$t.err" & CL=$!; PIDS="$PIDS $CL"
      for i in $(seq 100); do grep -q "^PRÊT" "core-$n-$t.out" 2>/dev/null && break; sleep 0.1; done
      CP=$(sed -n 's/^PRÊT //p' "core-$n-$t.out")
      [ -n "$CP" ] || { ko "$n-core-$t : Core de labo non démarré" "core-$n-$t.err"; continue; }
      NOEV=1; PAGE=6; cs=${CORE_S:-18}; [ "$t" = seize ] && cs=${SEIZE_S:-45}; run "$n-core-$t" $n "$cs" "$CP" "./netd-$n.sh" --lab-chat "$txt"; common "$n-core-$t"; NOEV=; PAGE=
      kill -TERM $CL; wait $CL 2>/dev/null || true
      want "$n-core-$t" "réponse 1 : .*$ans" "réponse affichée ($(sed -n 's/.*réponse 1 : \(.\{0,60\}\).*/\1/p' "$n-core-$t.log"))"
      if grep -q "BILAN.*$bil" "core-$n-$t.out"; then ok "$n-core-$t : Store Core : $(sed -n 's/^BILAN //p' "core-$n-$t.out")"
      else ko "$n-core-$t : bilan Core attendu « $bil »" "core-$n-$t.out"; fi
      if [ "$wel" = 1 ]; then want "$n-core-$t" "WELCOME 1, échecs 0" "une seule session TLS, aucun échec de transport"
      else want "$n-core-$t" "WELCOME $wel," "session Core retirée par le relais → reconnexion automatique ($wel sessions)"; fi
      if grep -q "rejeu SYNTHÉTIQUE" "$n-core-$t.log"; then ko "$n-core-$t : rejeu actif vers le Core" "$n-core-$t.log"; else ok "$n-core-$t : aucun rejeu de question vers le Core"; fi
      if [ "$t" = coupure ]; then   # correctif GPT a29b018 : nouvelle conversation après reconnexion, question 1 jamais renvoyée
        want "$n-core-$t" "réponse 2 : Core .labo. : Je peux" "question 2 (explicite) répondue dans une nouvelle conversation"
      fi
      if [ "$t" = seize ]; then
        want "$n-core-$t" "réponse 16 : .*Nouvelle conversation" "16e réponse : avis de nouvelle conversation"
        want "$n-core-$t" "réponse 17 : Core .labo." "17e question répondue après reconnexion automatique"
      fi
      if [ "$t" = multitour ]; then
        grep -q "réponse 3 : " "$n-core-$t.log" && ok "$n-core-$t : trois tours successifs dans la même conversation Core" || ko "$n-core-$t : 3 réponses attendues" "$n-core-$t.log"
      fi
      if [ "$t" = patiente ]; then
        ms=$(sed -n 's/.*réponse complète en \([0-9]*\) ms.*/\1/p' "$n-core-$t.log")
        [ -n "$ms" ] && [ "$ms" -ge 6000 ] && ok "$n-core-$t : attente Core de $ms ms traversée (WAIT), interface fluide" || ko "$n-core-$t : durée d'attente « $ms »" "$n-core-$t.log"
      fi
    done
  done
fi
{ [ "$ONLY" = chat ] || [ "$ONLY" = core ]; } && { [ -n "${KEEP_LOGS:-}" ] && cp "$W"/*.log "$KEEP_LOGS"/ 2>/dev/null; echo "RÉSUMÉ intégration réseau : réussis=$pass échoués=$fail (section chat seule)"; [ $fail -eq 0 ]; exit; }
# faux travailleurs (indépendants de l'architecture du travailleur : interface ARMv5)
P1=$(echo $PROFILS | cut -d' ' -f1)
for m in mute die badtype short flood session unsolicited padding badframe stall; do
  case $m in
    mute) pat="délai d'authentification";; die) pat="EOF";; badtype) pat="type d'enregistrement inconnu";;
    short) pat="tronqué";; flood) pat="AUTH_OK inattendu|en trop";; session) pat="autre session";;
    unsolicited) pat="non sollicitée|en trop";; padding) pat="enregistrement invalide";; badframe) pat="trame EDL1 invalide";;
    stall) pat="délai de requête";; esac
  run "$P1-faux-$m" $P1 5 "$PORT" "./fake-$m.sh" --net-setup-ms 2000; common "$P1-faux-$m"
  want "$P1-faux-$m" "$pat" "travailleur « $m » rejeté"
done
echo "RÉSUMÉ intégration réseau : réussis=$pass échoués=$fail"
[ $fail -eq 0 ]
