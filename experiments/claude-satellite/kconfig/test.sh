#!/bin/sh
# Tests de kconfig_gate.py (Claude, 20/12/2026) — configurations synthétiques.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); G="python3 $HERE/kconfig_gate.py"; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
base='CONFIG_ARM=y
CONFIG_ATAGS=y
CONFIG_BLK_DEV_INITRD=y
CONFIG_RD_GZIP=y
CONFIG_DEVTMPFS=y
CONFIG_PROC_FS=y
CONFIG_SYSFS=y
CONFIG_FB=y
CONFIG_INPUT_EVDEV=y
# CONFIG_MMC is not set
# CONFIG_NET is not set
CONFIG_MODULES_USE_ELF_REL=y'
printf '%s\n' "$base" >"$W/ok"; printf '%s\n' "$base" | gzip -n >"$W/ok.gz"
pass=0; fail=0
t() { want=$1; desc=$2; shift 2; $G "$@" >"$W/log" 2>&1; got=$?
  if [ $got = $want ]; then echo "PASS ($got) $desc"; pass=$((pass+1)); else echo "FAIL attendu $want obtenu $got : $desc"; sed 's/^/   /' "$W/log"; fail=$((fail+1)); fi; }
C="console=tty0 ro rdinit=/init sat.rotation=90"
t 0 "configuration conforme" --config "$W/ok" --cmdline "$C"
t 0 "config.gz conforme" --config "$W/ok.gz" --cmdline "$C"
for s in MMC=y MMC_SDHCI_TEGRA=y MMC_BLOCK=m MTD=y USB_STORAGE=m BLK_DEV_LOOP=y MODULES=y NET=y SND=y VIDEO_DEV=m SWAP=y HIBERNATION=y DEVMEM=y CMDLINE_FORCE=y; do
  { printf '%s\n' "$base"; echo "CONFIG_$s"; } >"$W/c"; t 1 "CONFIG_$s refusé" --config "$W/c" --cmdline "$C"
done
printf '%s\n' "$base" | grep -v DEVTMPFS >"$W/c"; t 1 "DEVTMPFS absent refusé" --config "$W/c" --cmdline "$C"
for c in "console=tty0 rdinit=/init" "$C root=/dev/mmcblk0p3" "$C resume=/dev/mmcblk0p5" "$C init=/bin/sh" \
         "$C rdinit=/bin/sh" "$C mtdparts=x" "$C ip=dhcp" "$C mmc_core.removable=0"; do
  t 1 "ligne refusée : « $c »" --config "$W/ok" --cmdline "$c"
done
: >"$W/empty"; t 1 "fichier vide refusé" --config "$W/empty" --cmdline "$C"
t 2 "fichier absent → usage/illisible" --config "$W/absent" --cmdline "$C"
echo "RÉSUMÉ kconfig_gate : $pass/$((pass+fail))"; [ $fail -eq 0 ]
