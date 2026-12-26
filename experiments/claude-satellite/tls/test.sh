#!/bin/sh
# Qualification mbedTLS 3.6 LTS + cœur EDL1 (GPT) sur ARM émulé — Claude, 20/12/2026.
# Usage : test.sh SYSROOTS MBEDTLS_BUILD_PREFIX GPT_DIR
#   MBEDTLS_BUILD_PREFIX : préfixe des arbres compilés, ex. /chemin/b- → b-armv5te, b-armv7-d16
#   GPT_DIR : experiments/gpt-satellite d'une extraction de la branche gpt/satellite-network-v1
# Laboratoire : loopback uniquement, CA et clés TEMPORAIRES (supprimées), relais
# Python de GPT (pi_relay.py) ; aucun réseau réel, aucune clé commise.
set -eu
[ $# -eq 3 ] || { echo "usage: $0 SYSROOTS MBEDTLS_BUILD_PREFIX GPT_DIR" >&2; exit 2; }
S=$1; MB=$2; G=$3; HERE=$(cd "$(dirname "$0")" && pwd); GATE="python3 $HERE/../neon-gate/isa_gate.py"
W=$(mktemp -d); trap 'kill $RELAY $TLS12 $BAD 2>/dev/null || true; rm -rf "$W"' EXIT
RELAY=""; TLS12=""; BAD=""
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
for n in armv5te armv7-d16; do
  B="$MB$n"
  "$S/$n/bin/musl-cc" -Os -std=c99 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$B/include" -I"$G/net" -I"$G/ui" "$HERE/edl1_mbedtls.c" "$G/net/sat_net.c" "$G/ui/panel.c" \
    "$B/library/libmbedtls.a" "$B/library/libmbedx509.a" "$B/library/libmbedcrypto.a" \
    -DMBEDTLS_PLATFORM_MEMORY -o "$W/edl1-$n"
  # variante de BANC seulement : /dev/random simulable, délai d'aléa 3 s
  "$S/$n/bin/musl-cc" -Os -std=c99 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$B/include" -I"$G/net" -I"$G/ui" "$HERE/edl1_mbedtls.c" "$G/net/sat_net.c" "$G/ui/panel.c" \
    "$B/library/libmbedtls.a" "$B/library/libmbedx509.a" "$B/library/libmbedcrypto.a" \
    -DMBEDTLS_PLATFORM_MEMORY -DEDL1_LAB_DEV_RANDOM_ENV -DEDL1_ENTROPY_TIMEOUT_S=3 -o "$W/edl1lab-$n"
done
# l'image ne doit pas contenir la porte de banc
if strings "$W/edl1-armv7-d16" | grep -q EDL1_LAB_DEV_RANDOM; then echo "FAIL porte de banc dans le binaire"; exit 1; fi
# gardes sans tube (revue GPT) : code vérifié, puis affichage
gate() { if "$@" >"$W/gate.log" 2>&1; then tail -1 "$W/gate.log"; else echo "ÉCHEC isa_gate :"; cat "$W/gate.log"; exit 1; fi; }
gate $GATE --profile tegra2 "$W/edl1-armv7-d16"
gate $GATE --profile tegra2 "$W/edl1lab-armv7-d16"
gate $GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/edl1-armv5te"
gate $GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/edl1lab-armv5te"

cd "$W"
o() { openssl "$@" 2>/dev/null; }
o req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 2 -subj "/CN=Eidolon isolated lab CA" \
  -keyout ca.key -out ca.crt -addext basicConstraints=critical,CA:TRUE -addext keyUsage=critical,keyCertSign,cRLSign
cert() { o req -new -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -subj "/CN=$1" -keyout "$1.key" -out "$1.csr"
  printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=%s\n%s' "$2" "$3" >"$1.ext"
  o x509 -req -in "$1.csr" -CA ca.crt -CAkey ca.key -CAcreateserial -days 2 -extfile "$1.ext" -out "$1.crt"; }
cert eidolon-pi-lab serverAuth "subjectAltName=DNS:eidolon-pi-lab
"
cert tablet-lab clientAuth ""
cert unapproved clientAuth ""
ALLOW=$(openssl x509 -in tablet-lab.crt -outform DER | sha256sum | cut -d' ' -f1)
PIN=$(openssl x509 -in eidolon-pi-lab.crt -pubkey -noout | openssl pkey -pubin -outform DER | sha256sum | cut -d' ' -f1)
EMPTY=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855   # sha256 d'une entrée vide = étape amont en échec
for v in "$ALLOW" "$PIN"; do [ ${#v} -eq 64 ] && [ "$v" != "$EMPTY" ] || { echo "ÉCHEC : empreinte de labo non calculée"; exit 1; }; done
python3 "$G/relay/pi_relay.py" --port 0 --ca ca.crt --cert eidolon-pi-lab.crt --key eidolon-pi-lab.key \
  --allow-client-sha256 "$ALLOW" >relay.out 2>relay.err & RELAY=$!
for i in $(seq 50); do grep -q "EDL1 LAB TLS 127.0.0.1:" relay.out 2>/dev/null && break; sleep 0.1; done
PORT=$(sed -n 's/^EDL1 LAB TLS 127.0.0.1:\([0-9]*\).*/\1/p' relay.out)
[ -n "$PORT" ] || { echo "relais non démarré"; cat relay.err; exit 1; }
# serveur TLS 1.2 seulement, pour vérifier l'absence de repli
python3 - "$W" >tls12.out 2>&1 <<'PY' & TLS12=$!
import socket, ssl, sys
w = sys.argv[1]
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
ctx.load_cert_chain(f"{w}/eidolon-pi-lab.crt", f"{w}/eidolon-pi-lab.key")
s = socket.socket(); s.bind(("127.0.0.1", 0)); s.listen(4); print(s.getsockname()[1], flush=True)
while True:
    c, _ = s.accept()
    try: ctx.wrap_socket(c, server_side=True).close()
    except Exception: c.close()
PY
for i in $(seq 50); do [ -s tls12.out ] && break; sleep 0.1; done
P12=$(head -1 tls12.out)
# certificats serveur piégés (bonne clé épinglée, CA de labo sauf « autreca ») :
# joker seul, CN seul sans SAN, expiré, pas encore valide, autre CA
python3 "$HERE/badcerts.py" "$W" eidolon-pi-lab
python3 - "$W" >bad.out 2>&1 <<'PY' & BAD=$!
import socket, ssl, sys, threading
w = sys.argv[1]
def serve(name):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(f"{w}/bad-{name}.crt", f"{w}/eidolon-pi-lab.key")
    ctx.verify_mode = ssl.CERT_REQUIRED; ctx.load_verify_locations(f"{w}/ca.crt")
    s = socket.socket(); s.bind(("127.0.0.1", 0)); s.listen(4)
    print(name, s.getsockname()[1], flush=True)
    def one(c):
        c.settimeout(10)
        try:
            t = ctx.wrap_socket(c, server_side=True); t.recv(64); t.close()
        except Exception: c.close()
    while True:
        c, _ = s.accept()
        threading.Thread(target=one, args=(c,), daemon=True).start()
names = ["joker", "cnseul", "expire", "futur", "autreca"]
for n in names: threading.Thread(target=serve, args=(n,), daemon=True).start()
threading.Event().wait()
PY
for i in $(seq 50); do [ "$(wc -l <bad.out 2>/dev/null || echo 0)" -ge 5 ] && break; sleep 0.1; done
bp() { awk -v n="$1" '$1==n{print $2}' bad.out; }
mkfifo random.fifo

pass=0; fail=0
# expectm CODE MOTIF DESC CMD… : code ET raison (motif dans la sortie) vérifiés
expectm() { motif=$2; want=$1; shift 2; expect "$want" "$@"; if ! grep -qE "$motif" log; then
  echo "FAIL raison attendue « $motif » absente"; sed 's/^/      /' log; fail=$((fail+1)); pass=$((pass-1)); fi; }
# chaque invocation est bornée à 60 s : un pair muet = échec (124), jamais un banc bloqué
expect() { want=$1; desc=$2; shift 2; set +e; timeout -k 5 60 "$@" >log 2>&1; got=$?; set -e; cp log "log.$pass.$fail"
  if [ "$got" = "$want" ]; then echo "PASS ($got) $desc"; pass=$((pass+1)); grep -E "^TLS|tas mbedTLS" log | sed 's/^/      /'
  else echo "FAIL attendu $want obtenu $got : $desc"; sed 's/^/      /' log; fail=$((fail+1)); fi; }
for spec in "armv5te:arm926,vfp=off" "armv7-d16:cortex-a9,vfp-d32=off,neon=off"; do
  n=${spec%%:*}; cpu=${spec#*:}; Q="qemu-arm -cpu $cpu $W/edl1-$n"
  expect 0 "$n : TLS 1.3 mTLS + SPKI + EDL1 (HELLO, SNAPSHOT, CLOCK, PING)" $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  expect 1 "$n : mauvaise épingle SPKI"            $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$(echo "$PIN" | tr 0-9a-f 1-9a-f0)"
  expect 1 "$n : mauvais nom de serveur (SAN)"     $Q 127.0.0.1 "$PORT" autre-nom ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  expect 1 "$n : certificat client signé mais non autorisé" $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt unapproved.crt unapproved.key "$PIN"
  expect 1 "$n : serveur TLS 1.2 seulement (pas de repli)" $Q 127.0.0.1 "$P12" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  bad() { expectm 1 "$2" "$n : certificat serveur piégé « $1 » (bonne épingle)" $Q 127.0.0.1 "$(bp $1)" "$3" ca.crt tablet-lab.crt tablet-lab.key "$PIN"; }
  bad joker   "SAN DNS exacts"          pi.eidolon-lab    # mbedTLS seul l'accepterait
  bad cnseul  "SAN DNS exacts"          eidolon-pi-lab    # mbedTLS seul l'accepterait (repli CN)
  bad expire  "has expired"             eidolon-pi-lab
  bad futur   "validity starts in the future" eidolon-pi-lab
  bad autreca "not correctly signed|isn't correctly signed|not trusted" eidolon-pi-lab
  expect 2 "$n : épingle en majuscules refusée"   $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$(echo "$PIN" | tr a-f A-F)"
  expect 2 "$n : épingle avec paire partielle (« 0 »+espace)" $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$(echo "$PIN" | sed 's/^../0 /')"
  expect 2 "$n : nom attendu avec joker refusé"   $Q 127.0.0.1 "$PORT" '*.lab' ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  # aléa : getrandom → ENOSYS (noyau ancien simulé par seccomp) et /dev/random
  # remplacé par une FIFO jamais alimentée → échec fermé code 3 dans le délai
  L="qemu-arm -cpu $cpu $W/edl1lab-$n"
  t0=$(date +%s)
  expectm 3 "aléa indisponible" "$n : getrandom absent + /dev/random bloquant → échec fermé borné" \
    env EDL1_LAB_DEV_RANDOM="$W/random.fifo" python3 "$HERE/enosys_getrandom.py" $L 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  echo "      durée $(( $(date +%s) - t0 )) s (borne 3 s)"
  expect 0 "$n : getrandom absent + /dev/random disponible (repli amont) → succès" \
    env EDL1_LAB_DEV_RANDOM=/dev/urandom python3 "$HERE/enosys_getrandom.py" $L 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
done
[ -n "${KEEP_LOGS:-}" ] && cp -r "$W" "$KEEP_LOGS"
ls -l "$W"/edl1-armv5te "$W"/edl1-armv7-d16 | awk '{print $5, $9}'
echo "RÉSUMÉ : réussis=$pass échoués=$fail"
[ $fail -eq 0 ]
