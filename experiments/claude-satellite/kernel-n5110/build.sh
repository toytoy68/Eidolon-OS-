#!/bin/bash
# Noyau de MIRE pour Samsung GT-N5110 « konawifi » (piste A) — Claude, 24/12/2026.
# Source verrouillée : LineageOS/android_kernel_samsung_smdk4412, branche cm-14.1,
# commit b7ffe7f2aea2391737cdeac2a33217ee0ea4f2ba (3.0.101), base de configuration
# lineageos_n5110_defconfig, puis config-mire-n5110 (sans stockage, réseau, son,
# caméra, modules, débogage ; IKCONFIG + gzip ; ligne intégrée vide, sans EXTEND).
# Correctifs minimaux (patches/0001) : assembleur récent (sections "ax"/"a"),
# put_user/get_user avec GCC ≥ 5 (registres liés après évaluation), en-tête
# compiler-gcc9.h, et dépendances cassées quand MMC/NET/SND/MEDIA sont retirés
# (io.h, WM1811, MHL, LMK). Chaîne : arm-linux-gnueabi-gcc-9 (Ubuntu 9.5.0).
# Usage : build.sh KSRC OUT       (KSRC = extraction git PROPRE au commit verrouillé)
set -eu
KSRC=$1; OUT=$2; HERE=$(cd "$(dirname "$0")" && pwd)
PIN=b7ffe7f2aea2391737cdeac2a33217ee0ea4f2ba
[ "$(git -C "$KSRC" rev-parse HEAD)" = "$PIN" ] || { echo "ÉCHEC : HEAD ≠ $PIN" >&2; exit 1; }
[ -z "$(git -C "$KSRC" status --porcelain --untracked-files=all)" ] || { echo "ÉCHEC : arbre source modifié" >&2; exit 1; }
CC=arm-linux-gnueabi-gcc-9; command -v $CC >/dev/null || { echo "ÉCHEC : $CC absent" >&2; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"; T="$OUT/src"
git -C "$KSRC" archive --prefix=src/ HEAD | tar -x -C "$OUT"
( cd "$T" && git apply --whitespace=nowarn "$HERE/patches/0001-eidolon-mire-n5110-gcc9.patch" )
cp "$HERE/config-mire-n5110" "$OUT/.config.in"
mkdir -p "$OUT/obj"; cp "$HERE/config-mire-n5110" "$OUT/obj/.config"
export KBUILD_BUILD_TIMESTAMP="2026-12-24 00:00:00 UTC" KBUILD_BUILD_USER=eidolon KBUILD_BUILD_HOST=eidolon-lab LC_ALL=C TZ=UTC
K="make -C $T ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- CC=$CC O=$OUT/obj"
yes "" | $K oldconfig >/dev/null 2>&1
# la configuration effective doit être EXACTEMENT celle relue (aucune option ajoutée en silence)
sym() { grep -E '^(CONFIG_|# CONFIG_[A-Za-z0-9_]+ is not set$)' "$1"; }
if ! diff <(sym "$HERE/config-mire-n5110") <(sym "$OUT/obj/.config") >"$OUT/config.diff"; then
  echo "ÉCHEC : configuration effective ≠ config-mire-n5110 :"; head -20 "$OUT/config.diff"; exit 1; fi
$K -j"$(nproc)" KCFLAGS="-std=gnu89 -fno-pie -Wno-error -ffile-prefix-map=$T/= -ffile-prefix-map=$OUT/obj/=" KAFLAGS="-ffile-prefix-map=$T/= -ffile-prefix-map=$OUT/obj/= -Wa,--debug-prefix-map=$T/=" LDFLAGS_BUILD_ID= zImage >"$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; exit 1; }
Z="$OUT/obj/arch/arm/boot/zImage"; cp "$Z" "$OUT/zImage"
python3 "$HERE/../kconfig/kconfig_gate.py" --config "$OUT/obj/.config" --cmdline "console=tty0 ro rdinit=/init" | head -1
printf 'source=LineageOS/android_kernel_samsung_smdk4412@%s\npatch_sha256=%s\nconfig_sha256=%s\ntoolchain=%s\nzImage_sha256=%s\nzImage_octets=%s\n' \
  "$PIN" "$(sha256sum "$HERE/patches/0001-eidolon-mire-n5110-gcc9.patch" | cut -d' ' -f1)" "$(sha256sum "$OUT/obj/.config" | cut -d' ' -f1)" \
  "$($CC --version | head -1)" "$(sha256sum "$OUT/zImage" | cut -d' ' -f1)" "$(stat -c %s "$OUT/zImage")" | tee "$OUT/MANIFEST-noyau.txt"
