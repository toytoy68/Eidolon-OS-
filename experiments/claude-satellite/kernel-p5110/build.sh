#!/bin/bash
# Noyau AMONT de mire pour Samsung GT-P5110 « espresso10 » (TI OMAP4430) — Claude, 26/12/2026.
# ÉTUDE HORS MATÉRIEL : rien ici n'autorise un flash (R11). Tablette pas encore reçue.
# Source verrouillée : torvalds/linux tag v7.4 = 87b69755cfd30f028f8f8822a7f1ea88036f7d88
# (premier tag contenant omap4-samsung-espresso10.dts : v7.1 ; blob du DTS 558dc3c0…).
# Base : omap2plus_defconfig réduit (config-mire-p5110) : sans bloc/MMC/réseau/son/USB/
# modules/debugfs ; omapdrm + lvds-codec + panel-lvds + pwm-backlight + RMI4 F11 ;
# ARM_APPENDED_DTB + ATAG_DTB_COMPAT (le chargeur Samsung parle ATAG), IKCONFIG, gzip.
# Sorties : zImage, DTB espresso10, zImage-dtb (DTB ajouté, pour le format d'image du
# chargeur Samsung — à confirmer sur l'appareil et contre une image connue qui démarre).
# Usage : build.sh DEPOT_LINUX OUT
set -eu
SRC=$1; OUT=$2; HERE=$(cd "$(dirname "$0")" && pwd)
PIN=87b69755cfd30f028f8f8822a7f1ea88036f7d88; CFG="$HERE/config-mire-p5110"
DTB=ti/omap/omap4-samsung-espresso10.dtb
[ "$(git -C "$SRC" rev-parse HEAD)" = "$PIN" ] || { echo "ÉCHEC : HEAD ≠ v7.4 ($PIN)" >&2; exit 1; }
[ -z "$(git -C "$SRC" status --porcelain --untracked-files=no)" ] || { echo "ÉCHEC : arbre source modifié" >&2; exit 1; }
CC=arm-linux-gnueabihf-gcc; command -v $CC >/dev/null || { echo "ÉCHEC : $CC absent" >&2; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT/obj"; cp "$CFG" "$OUT/obj/.config"
export SOURCE_DATE_EPOCH=1798243200 KBUILD_BUILD_TIMESTAMP="2026-12-26 00:00:00 UTC" KBUILD_BUILD_USER=eidolon KBUILD_BUILD_HOST=eidolon-lab LC_ALL=C TZ=UTC
K="make -C $SRC ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- O=$OUT/obj"
$K olddefconfig >/dev/null 2>&1
sym() { grep -E '^(CONFIG_|# CONFIG_[A-Za-z0-9_]+ is not set$)' "$1" | grep -v '^CONFIG_\(CC_VERSION_TEXT\|GCC_VERSION\|AS_VERSION\|LD_VERSION\|PAHOLE_VERSION\)='; }
diff <(sym "$CFG") <(sym "$OUT/obj/.config") >"$OUT/config.diff" || { echo "ÉCHEC : configuration effective ≠ config-mire-p5110"; head -20 "$OUT/config.diff"; exit 1; }
$K -j"$(nproc)" KCFLAGS="-ffile-prefix-map=$SRC/= -ffile-prefix-map=$OUT/obj/=" zImage $DTB >"$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; exit 1; }
cp "$OUT/obj/arch/arm/boot/zImage" "$OUT/zImage"; cp "$OUT/obj/arch/arm/boot/dts/$DTB" "$OUT/espresso10.dtb"
cat "$OUT/zImage" "$OUT/espresso10.dtb" > "$OUT/zImage-dtb"
python3 "$HERE/../kconfig/kconfig_gate.py" --config "$OUT/obj/.config" --cmdline "console=tty0 ro rdinit=/init sat.drm" | head -1
{ printf 'source=torvalds/linux@%s (v7.4)\nconfig_sha256=%s\ntoolchain=%s\n' "$PIN" "$(sha256sum "$OUT/obj/.config" | cut -d' ' -f1)" "$($CC --version | head -1)"
  for f in zImage espresso10.dtb zImage-dtb; do printf '%s sha256=%s octets=%s\n' "$f" "$(sha256sum "$OUT/$f" | cut -d' ' -f1)" "$(stat -c %s "$OUT/$f")"; done; } | tee "$OUT/MANIFEST-noyau.txt"
