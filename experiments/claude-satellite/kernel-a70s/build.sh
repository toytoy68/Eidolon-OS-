#!/bin/sh
# Noyau Archos A70S (Gen8, 2.6.29-omap1) depuis les sources GPL officielles d'Archos —
# Claude, 31/12/2026. Usage : build.sh SOURCES_ARCHOS SORTIE
#   SOURCES_ARCHOS = clone de github.com/archos-sa/archos-gpl-gen8-kernel (vérifié au commit ci-dessous)
# Le noyau garde la ligne de commande codée en dur pour l'A70S (CMDLINE0, archos-fixup.c) :
# console=ttyS2, omapfb.vram=0:3686400. Avec une image RAM, le noyau lance /init (rdinit) :
# l'init=/linuxrc de CMDLINE0 ne sert pas. Rien n'est flashé par ce script.
set -eu
[ $# -eq 2 ] || { echo "usage: $0 SOURCES_ARCHOS SORTIE" >&2; exit 2; }
SRC=$1; OUT=$2; HERE=$(cd "$(dirname "$0")" && pwd)
PIN=4955aac8bd9c657160280b5283a64e09a43c30c5
[ "$(git -C "$SRC" rev-parse HEAD)" = "$PIN" ] || { echo "ÉCHEC : sources Archos pas au commit $PIN"; exit 1; }
# dossier de construction FIXE : les chemins (__FILE__) entrent dans l'image
B=/tmp/eidolon-a70s-kernel; rm -rf "$B"; mkdir -p "$B"; trap 'rm -rf "$B"' EXIT
git -C "$SRC" archive --format=tar "$PIN" | tar -x -C "$B"
python3 "$HERE/fixups.py" "$B"
cp "$B/linux.config" "$B/.config"
# première image : ni stockage USB (archos_hdd.c ne compile pas dans la publication GPL), ni
# ASoC (soc-dai.h : membre « codec » en double dans la publication), ni OABI (EABI seulement)
sed -i 's/^CONFIG_OABI_COMPAT=y/# CONFIG_OABI_COMPAT is not set/; s/^CONFIG_USB_STORAGE=y/# CONFIG_USB_STORAGE is not set/; s/^CONFIG_SND_SOC=y/# CONFIG_SND_SOC is not set/' "$B/.config"
M="make -C $B ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- CC=arm-linux-gnueabi-gcc-9 HOSTCC=gcc"
export KBUILD_BUILD_TIMESTAMP="Thu Dec 31 00:00:00 UTC 2026" KBUILD_BUILD_TIME=00:00:00 KBUILD_BUILD_USER=eidolon KBUILD_BUILD_HOST=eidolon KBUILD_BUILD_VERSION=1
export LC_ALL=C TZ=UTC
yes "" | $M oldconfig >/dev/null 2>&1
for o in CONFIG_MACH_ARCHOS_A70S=y CONFIG_CPU_V7=y CONFIG_VFP=y CONFIG_TMPFS=y CONFIG_BLK_DEV_INITRD=y CONFIG_INPUT_EVDEV=y CONFIG_FB_OMAP2=y CONFIG_USB_HID=y; do
  grep -qx "$o" "$B/.config" || { echo "ÉCHEC configuration : $o absent"; exit 1; }; done
for o in CONFIG_OABI_COMPAT=y CONFIG_USB_STORAGE=y CONFIG_SND_SOC=y CONFIG_HAS_TLS_REG=y; do
  ! grep -qx "$o" "$B/.config" || { echo "ÉCHEC configuration : $o présent"; exit 1; }; done
K='KCFLAGS=-std=gnu89 -fno-pie -fno-stack-protector -fcommon -fno-delete-null-pointer-checks -Wno-error -Wno-attributes -Wno-address-of-packed-member -Wno-format-truncation -Wno-stringop-truncation'
$M "$K" -j"$(nproc)" zImage >"$B/build.log" 2>&1 || { tail -30 "$B/build.log"; exit 1; }
! grep -q "\.err encountered" "$B/build.log"
mkdir -p "$OUT"; cp "$B/arch/arm/boot/zImage" "$OUT/zImage-a70s"; grep -v '^# [A-Z][a-z][a-z] [A-Z][a-z][a-z] .* 20[0-9][0-9]$' "$B/.config" >"$OUT/config-a70s"
strings "$B/vmlinux" | grep -m1 "Linux version" >"$OUT/version-a70s.txt"
sha256sum "$OUT/zImage-a70s" "$OUT/config-a70s"
