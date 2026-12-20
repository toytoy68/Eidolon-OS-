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
W=$(mktemp -d); trap 'kill $RELAY $TLS12 2>/dev/null || true; rm -rf "$W"' EXIT
RELAY=""; TLS12=""
H5=$(awk '/^armv5te/{for(i=1;i<=NF;i++) if($i ~ /^sha256=/){sub("sha256=","",$i); print $i}}' "$S/MANIFEST.txt")
for n in armv5te armv7-d16; do
  B="$MB$n"
  "$S/$n/bin/musl-cc" -Os -std=c99 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$B/include" -I"$G/net" -I"$G/ui" "$HERE/edl1_mbedtls.c" "$G/net/sat_net.c" "$G/ui/panel.c" \
    "$B/library/libmbedtls.a" "$B/library/libmbedx509.a" "$B/library/libmbedcrypto.a" \
    -Wl,--wrap=calloc,--wrap=free -o "$W/edl1-$n"
done
$GATE --profile tegra2 "$W/edl1-armv7-d16" | tail -1
$GATE --profile armv5te --musl-rt-libc "$S/armv5te/lib/libc.a" --musl-rt-sha256 "$H5" "$W/edl1-armv5te" | tail -1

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

pass=0; fail=0
expect() { want=$1; desc=$2; shift 2; set +e; "$@" >log 2>&1; got=$?; set -e
  if [ "$got" = "$want" ]; then echo "PASS ($got) $desc"; pass=$((pass+1)); grep -E "^TLS|tas maximal" log | sed 's/^/      /'
  else echo "FAIL attendu $want obtenu $got : $desc"; sed 's/^/      /' log; fail=$((fail+1)); fi; }
for spec in "armv5te:arm926,vfp=off" "armv7-d16:cortex-a9,vfp-d32=off,neon=off"; do
  n=${spec%%:*}; cpu=${spec#*:}; Q="qemu-arm -cpu $cpu $W/edl1-$n"
  expect 0 "$n : TLS 1.3 mTLS + SPKI + EDL1 (HELLO, SNAPSHOT, CLOCK, PING)" $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  expect 1 "$n : mauvaise épingle SPKI"            $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$(echo "$PIN" | tr 0-9a-f 1-9a-f0)"
  expect 1 "$n : mauvais nom de serveur (SAN)"     $Q 127.0.0.1 "$PORT" autre-nom ca.crt tablet-lab.crt tablet-lab.key "$PIN"
  expect 1 "$n : certificat client signé mais non autorisé" $Q 127.0.0.1 "$PORT" eidolon-pi-lab ca.crt unapproved.crt unapproved.key "$PIN"
  expect 1 "$n : serveur TLS 1.2 seulement (pas de repli)" $Q 127.0.0.1 "$P12" eidolon-pi-lab ca.crt tablet-lab.crt tablet-lab.key "$PIN"
done
ls -l "$W"/edl1-armv5te "$W"/edl1-armv7-d16 | awk '{print $5, $9}'
echo "RÉSUMÉ : réussis=$pass échoués=$fail"
[ $fail -eq 0 ]
