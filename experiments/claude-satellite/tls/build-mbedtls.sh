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
fw_want=ced31491c5ec907a6be533512f19dc1779230ac1
# Provenance (revue GPT 7894091609) : commit EFFECTIVEMENT extrait dans les deux
# arbres (pas seulement le gitlink), arbres propres (aucune modification, aucun
# fichier non suivi), sous-module réellement initialisé.
chk() { [ "$2" = "$3" ] || { echo "ÉCHEC provenance : $1 $2 ≠ $3" >&2; exit 1; }; }
chk "HEAD mbedtls" "$(git -C "$SRC" rev-parse HEAD 2>/dev/null || echo inconnu)" "$want"
chk "gitlink framework" "$(git -C "$SRC" ls-tree HEAD framework | awk '{print $3}')" "$fw_want"
[ -e "$SRC/framework/.git" ] || { echo "ÉCHEC provenance : sous-module framework non initialisé (copie hors git)" >&2; exit 1; }
chk "toplevel framework" "$(git -C "$SRC/framework" rev-parse --show-toplevel)" "$(cd "$SRC/framework" && pwd -P)"
chk "HEAD framework" "$(git -C "$SRC/framework" rev-parse HEAD)" "$fw_want"
for t in "$SRC" "$SRC/framework"; do
  d=$(git -C "$t" status --porcelain --untracked-files=all | head -5)
  [ -z "$d" ] || { echo "ÉCHEC provenance : arbre $t modifié :" >&2; echo "$d" >&2; exit 1; }
done
echo "provenance : mbedtls $want + framework $fw_want, arbres propres (signature d'étiquette NON vérifiée)"
for p in armv5te:arm-linux-gnueabi armv7-d16:arm-linux-gnueabihf; do
  n=${p%%:*}; t=${p#*:}; D="$OUT$n"
  rm -rf "$D"; mkdir -p "$D"; git -C "$SRC" archive HEAD | tar -x -C "$D"
  git -C "$SRC/framework" archive HEAD | tar -x -C "$D/framework"   # export propre des commits verrouillés
  make -C "$D/library" -j"$(nproc)" CC="$S/$n/bin/musl-cc" AR="$t-ar" \
    CFLAGS="-Os -ffunction-sections -fdata-sections -DMBEDTLS_PLATFORM_MEMORY -I../include -I../framework/include" \
    libmbedcrypto.a libmbedx509.a libmbedtls.a >"$D.log" 2>&1 || { tail -20 "$D.log"; exit 1; }
  ls -l "$D"/library/*.a
done
