#!/bin/sh
# Noyau Archos A70S (Gen8, 2.6.29-omap1) depuis les sources GPL officielles d'Archos —
# Claude, 31/12/2026. Usage : build.sh SOURCES_ARCHOS SORTIE [diag]
#   SOURCES_ARCHOS = clone de github.com/archos-sa/archos-gpl-gen8-kernel (vérifié au commit ci-dessous)
# Le noyau garde la ligne de commande codée en dur pour l'A70S (CMDLINE0, archos-fixup.c) :
# console=ttyS2, omapfb.vram=0:3686400. Avec une image RAM, le noyau lance /init (rdinit) :
# l'init=/linuxrc de CMDLINE0 ne sert pas. Rien n'est flashé par ce script.
set -eu
[ $# -eq 2 ] || [ $# -eq 3 -a "${3:-}" = diag ] || { echo "usage: $0 SOURCES_ARCHOS SORTIE [diag]" >&2; exit 2; }
SRC=$1; OUT=$2; V=${3:-}; HERE=$(cd "$(dirname "$0")" && pwd)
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
if [ "$V" = diag ]; then
  # variante DIAGNOSTIC (01/01/2027, logo Archos figé au 1er essai, aucun journal) : tout à
  # l'ÉCRAN, puisque la seule console est ttyS2. Pingouin = noyau lancé et omapfb actif ;
  # texte = où ça s'arrête (initcall_debug, horodatage) ; panique sans redémarrage (sinon
  # le logo Archos revient 5 s plus tard et masque le message) ; sat.fbpan lu par sat-init.
  # Ligne de commande A70S = CMDLINE0 d'Archos + console=tty0 (dernière = /dev/console).
  python3 - "$B/.config" <<'PY'
import re,sys
p=sys.argv[1]; s=open(p).read()
old=re.search(r'^CONFIG_CMDLINE0="([^"]*)"$', s, re.M).group(1)
new=old.replace('console=ttyS2,115200n8', 'console=ttyS2,115200n8 console=tty0') + ' ignore_loglevel initcall_debug printk.time=1 sat.fbpan'
s=s.replace('CONFIG_CMDLINE0="%s"' % old, 'CONFIG_CMDLINE0="%s"' % new)
s=s.replace('CONFIG_PANIC_TIMEOUT=5', 'CONFIG_PANIC_TIMEOUT=0')
for k in ['FRAMEBUFFER_CONSOLE', 'LOGO', 'PRINTK_TIME']:
    s=s.replace('# CONFIG_%s is not set' % k, 'CONFIG_%s=y' % k)
open(p,'w').write(s)
PY
fi
M="make -C $B ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- CC=arm-linux-gnueabi-gcc-9 HOSTCC=gcc"
export KBUILD_BUILD_TIMESTAMP="Thu Dec 31 00:00:00 UTC 2026" KBUILD_BUILD_TIME=00:00:00 KBUILD_BUILD_USER=eidolon KBUILD_BUILD_HOST=eidolon KBUILD_BUILD_VERSION=1
export LC_ALL=C TZ=UTC
yes "" | $M oldconfig >/dev/null 2>&1
[ "$V" != diag ] || for o in CONFIG_FRAMEBUFFER_CONSOLE=y CONFIG_LOGO=y CONFIG_LOGO_LINUX_CLUT224=y CONFIG_PANIC_TIMEOUT=0 CONFIG_FONT_8x16=y; do
  grep -qx "$o" "$B/.config" || { echo "ÉCHEC configuration diag : $o absent"; exit 1; }; done
[ "$V" != diag ] || grep -q '^CONFIG_CMDLINE0=".*console=tty0 .*sat.fbpan"$' "$B/.config" || { echo "ÉCHEC CMDLINE0 diag"; exit 1; }
for o in CONFIG_MACH_ARCHOS_A70S=y CONFIG_CPU_V7=y CONFIG_VFP=y CONFIG_TMPFS=y CONFIG_BLK_DEV_INITRD=y CONFIG_INPUT_EVDEV=y CONFIG_FB_OMAP2=y CONFIG_USB_HID=y; do
  grep -qx "$o" "$B/.config" || { echo "ÉCHEC configuration : $o absent"; exit 1; }; done
for o in CONFIG_OABI_COMPAT=y CONFIG_USB_STORAGE=y CONFIG_SND_SOC=y CONFIG_HAS_TLS_REG=y; do
  ! grep -qx "$o" "$B/.config" || { echo "ÉCHEC configuration : $o présent"; exit 1; }; done
K='KCFLAGS=-std=gnu89 -fno-pie -fno-stack-protector -fcommon -fno-delete-null-pointer-checks -Wno-error -Wno-attributes -Wno-address-of-packed-member -Wno-format-truncation -Wno-stringop-truncation'
$M "$K" -j"$(nproc)" zImage >"$B/build.log" 2>&1 || { tail -30 "$B/build.log"; exit 1; }
! grep -q "\.err encountered" "$B/build.log"
if command -v qemu-system-arm >/dev/null; then python3 "$HERE/qemu_decomp_check.py" "$B/arch/arm/boot/zImage"; fi
S=${V:+-$V}
mkdir -p "$OUT"; cp "$B/arch/arm/boot/zImage" "$OUT/zImage-a70s$S"; grep -v '^# [A-Z][a-z][a-z] [A-Z][a-z][a-z] .* 20[0-9][0-9]$' "$B/.config" >"$OUT/config-a70s$S"
strings "$B/vmlinux" | grep -m1 "Linux version" >"$OUT/version-a70s$S.txt"
sha256sum "$OUT/zImage-a70s$S" "$OUT/config-a70s$S"
