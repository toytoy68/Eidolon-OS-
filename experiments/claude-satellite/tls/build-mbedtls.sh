#!/bin/sh
# Compile mbedTLS 3.6 LTS (configuration PAR DÉFAUT + MBEDTLS_PLATFORM_MEMORY
# pour un compteur de tas par rappels dédiés ; non réduite) pour les deux
# sysroots musl — Claude, 20/12/2026.
# Usage : build-mbedtls.sh SYSROOTS MBEDTLS_SRC OUT_PREFIX
#   MBEDTLS_SRC : arbre mbedtls-3.6.8 (commit 82e69999f91126589a28b70dd75b69fbcabe2711)
#                 avec le sous-module framework (ced31491c5ec907a6be533512f19dc1779230ac1)
#   Produit OUT_PREFIX{armv5te,armv7-d16}/library/lib{mbedcrypto,mbedx509,mbedtls}.a
# Provenance : étiquette GitHub mbedtls-3.6.8 ; signature d'étiquette NON vérifiée
# dans ma session (clé non disponible) — à vérifier avant tout usage hors labo.
set -eu
[ $# -eq 3 ] || { echo "usage: $0 SYSROOTS MBEDTLS_SRC OUT_PREFIX" >&2; exit 2; }
S=$1; SRC=$2; OUT=$3
want=82e69999f91126589a28b70dd75b69fbcabe2711
got=$(git -C "$SRC" rev-parse HEAD 2>/dev/null || echo inconnu)
[ "$got" = "$want" ] || { echo "ÉCHEC : commit $got ≠ $want attendu (provenance)" >&2; exit 1; }
fw_want=ced31491c5ec907a6be533512f19dc1779230ac1
fw_got=$(git -C "$SRC" ls-tree HEAD framework | awk '{print $3}')
[ "$fw_got" = "$fw_want" ] || { echo "ÉCHEC : sous-module framework $fw_got ≠ $fw_want" >&2; exit 1; }
[ -f "$SRC/framework/scripts/generate_ssl_debug_helpers.py" ] || { echo "ÉCHEC : framework absent" >&2; exit 1; }
for p in armv5te:arm-linux-gnueabi armv7-d16:arm-linux-gnueabihf; do
  n=${p%%:*}; t=${p#*:}; D="$OUT$n"
  rm -rf "$D"; cp -r "$SRC" "$D"
  make -C "$D/library" -j"$(nproc)" CC="$S/$n/bin/musl-cc" AR="$t-ar" \
    CFLAGS="-Os -ffunction-sections -fdata-sections -DMBEDTLS_PLATFORM_MEMORY -I../include -I../framework/include" \
    libmbedcrypto.a libmbedx509.a libmbedtls.a >"$D.log" 2>&1 || { tail -20 "$D.log"; exit 1; }
  ls -l "$D"/library/*.a
done
