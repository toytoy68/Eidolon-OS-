#!/bin/bash
# Noyau de MIRE pour Samsung SM-T560 « gtelwifi » (Spreadtrum SC7730SE / sc8830) — Claude, 25/12/2026.
# Cible INDÉPENDANTE du GT-N5110 : rien de konawifi n'est réutilisé (ni source, ni config).
# Source verrouillée : github.com/codeworkx/gtelwifi_kernel_kitchen, commit
# 7890f2f4811780b56d4d438fb2f06ddb1cc9d571 (23/11/2017), dossier kernel/ (Linux 3.10.17,
# source constructeur publiée par codeworkx ; identité avec le paquet Samsung OSRC
# du firmware T560XXU0APL1 NON vérifiée — voir README).
# Base : gtelwifi-dt_hw07_defconfig (celle du script boot.sh de la même source),
# puis config-mire-t560 : sans MMC/bloc… (voir README), IKCONFIG + gzip, ligne intégrée vide.
# Correctifs minimaux (patches/0001) : assembleur récent (sections "ax"/"a"), dtc yylloc,
# return_address et put_user/get_user avec GCC ≥ 5, compiler-gcc9.h, deux « select »
# Kconfig manquants (REGMAP_I2C pour SM5504, GENERIC_ALLOCATOR pour l'IOMMU sprd).
# Chaîne : arm-linux-gnueabi-gcc-9 (Ubuntu 9.5.0). Sorties : zImage + DTB gtelwifi rev*.
# Usage : build.sh DEPOT_KITCHEN OUT [diag]   (extraction git PROPRE au commit verrouillé)
#   diag : config-diag-t560 = config-mire + gadget série ACM seul (journal vers le Pi),
#          contrôlée par kconfig_gate --allow-usb-acm ; image de banc, jamais de produit.
set -eu
SRC=$1; OUT=$2; VAR=${3:-mire}; HERE=$(cd "$(dirname "$0")" && pwd)
PIN=7890f2f4811780b56d4d438fb2f06ddb1cc9d571
PATCH="$HERE/patches/0001-eidolon-mire-t560-gcc9.patch"; CFG="$HERE/config-mire-t560"; GATEX=""
case $VAR in mire) ;; diag) CFG="$HERE/config-diag-t560"; GATEX=--allow-usb-acm ;; *) echo "variante inconnue : $VAR" >&2; exit 2 ;; esac
[ "$(git -C "$SRC" rev-parse HEAD)" = "$PIN" ] || { echo "ÉCHEC : HEAD ≠ $PIN" >&2; exit 1; }
[ -z "$(git -C "$SRC" status --porcelain --untracked-files=all)" ] || { echo "ÉCHEC : arbre source modifié" >&2; exit 1; }
CC=arm-linux-gnueabi-gcc-9; command -v $CC >/dev/null || { echo "ÉCHEC : $CC absent" >&2; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT/src"; T="$OUT/src"
git -C "$SRC" archive HEAD:kernel | tar -x -C "$T"
( cd "$T" && git apply --whitespace=nowarn "$PATCH" )
# garde-fous matériels du correctif : aucune écriture du micrologiciel tactile, aucune programmation eFuse
grep -q 'if (0 && !forced && ts_check_need_upgrade' "$T/drivers/input/touchscreen/zt7554_ts.c" &&
grep -q 'ecriture du micrologiciel tactile refusee' "$T/drivers/input/touchscreen/zt7554_ts.c" &&
grep -q 'return -EPERM;' "$T/drivers/misc/sprd_otp/core.c" || { echo "ÉCHEC : garde-fous tactile/eFuse absents" >&2; exit 1; }
mkdir -p "$OUT/obj"; cp "$CFG" "$OUT/obj/.config"
export SOURCE_DATE_EPOCH=1798156800 KBUILD_BUILD_TIMESTAMP="2026-12-25 00:00:00 UTC" KBUILD_BUILD_USER=eidolon KBUILD_BUILD_HOST=eidolon-lab LC_ALL=C TZ=UTC
K="make -C $T ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- CC=$CC O=$OUT/obj"
$K olddefconfig >/dev/null 2>&1
sym() { grep -E '^(CONFIG_|# CONFIG_[A-Za-z0-9_]+ is not set$)' "$1"; }
if ! diff <(sym "$CFG") <(sym "$OUT/obj/.config") >"$OUT/config.diff"; then
  echo "ÉCHEC : configuration effective ≠ $(basename "$CFG") :"; head -20 "$OUT/config.diff"; exit 1; fi
PM="-ffile-prefix-map=$T/= -ffile-prefix-map=$OUT/obj/="
$K -j"$(nproc)" KCFLAGS="-fno-pie -Wno-error -Wno-attributes -fcommon $PM" HOSTCFLAGS="-fcommon" \
   KAFLAGS="$PM -Wa,--debug-prefix-map=$T/=" LDFLAGS_BUILD_ID= zImage dtbs >"$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; exit 1; }
cp "$OUT/obj/arch/arm/boot/zImage" "$OUT/zImage"
mkdir -p "$OUT/dtb"; cp "$OUT"/obj/arch/arm/boot/dts/sprd-scx35_gtelwifi_rev*.dtb "$OUT/dtb/"
python3 "$HERE/../kconfig/kconfig_gate.py" --config "$OUT/obj/.config" --cmdline "console=tty0 ro rdinit=/init" $GATEX | head -1
{ printf 'variante=%s\n' "$VAR"; printf 'source=codeworkx/gtelwifi_kernel_kitchen@%s:kernel\npatch_sha256=%s\nconfig_sha256=%s\ntoolchain=%s\nzImage_sha256=%s\nzImage_octets=%s\n' \
  "$PIN" "$(sha256sum "$PATCH" | cut -d' ' -f1)" "$(sha256sum "$OUT/obj/.config" | cut -d' ' -f1)" \
  "$($CC --version | head -1)" "$(sha256sum "$OUT/zImage" | cut -d' ' -f1)" "$(stat -c %s "$OUT/zImage")"
  for d in "$OUT"/dtb/*.dtb; do printf 'dtb %s sha256=%s\n' "$(basename "$d")" "$(sha256sum "$d" | cut -d' ' -f1)"; done; } | tee "$OUT/MANIFEST-noyau.txt"
