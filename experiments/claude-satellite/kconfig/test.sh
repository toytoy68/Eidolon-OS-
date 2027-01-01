#!/bin/sh
# Tests du pré-filtre kconfig_gate.py v2 (Claude, 20/12/2026) — configurations et
# images SYNTHÉTIQUES ; cas « GPT » = cas acceptés par la v1 (revue 7894346611).
set -u
HERE=$(cd "$(dirname "$0")" && pwd); G="python3 $HERE/kconfig_gate.py"; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
base='#
# Linux/arm Kernel Configuration
#
CONFIG_ARM=y
CONFIG_ATAGS=y
CONFIG_BLK_DEV_INITRD=y
CONFIG_INITRAMFS_SOURCE=""
CONFIG_RD_GZIP=y
CONFIG_DEVTMPFS=y
CONFIG_PROC_FS=y
CONFIG_SYSFS=y
CONFIG_FB=y
CONFIG_INPUT_EVDEV=y
CONFIG_IKCONFIG=y
CONFIG_KERNEL_GZIP=y
CONFIG_LOG_BUF_SHIFT=17
CONFIG_PAGE_OFFSET=0xC0000000
# CONFIG_MMC is not set
# CONFIG_BLOCK is not set
# CONFIG_NET is not set
CONFIG_MODULES_USE_ELF_REL=y'
printf '%s\n' "$base" >"$W/ok"; printf '%s\n' "$base" | gzip -n >"$W/ok.gz"
pass=0; fail=0
t() { want=$1; desc=$2; shift 2; $G "$@" >"$W/log" 2>&1; got=$?; [ -n "${SHOW:-}" ] && grep -h "ÉCHEC barrière" "$W/log" | head -2 | sed "s/^/      /"
  if [ $got = $want ]; then echo "PASS ($got) $desc"; pass=$((pass+1)); else echo "FAIL attendu $want obtenu $got : $desc"; sed 's/^/   /' "$W/log"; fail=$((fail+1)); fi; }
add() { { printf '%s\n' "$base"; printf '%b\n' "$1"; } >"$W/c"; }
C="console=tty0 ro rdinit=/init sat.rotation=90"
t 0 "configuration conforme" --config "$W/ok" --cmdline "$C"
t 0 "config.gz conforme" --config "$W/ok.gz" --cmdline "$C"
for s in MMC=y MMC_SDHCI_TEGRA=y MMC_BLOCK=m MTD=y USB_STORAGE=m BLK_DEV_LOOP=y MODULES=y NET=y SND=y VIDEO_DEV=m \
         SWAP=y HIBERNATION=y DEVMEM=y CMDLINE_FORCE=y NVMEM=y DEBUG_FS=y UIO=y GPIO_SYSFS=y USB_GADGET=y USB_F_MASS_STORAGE=m PROC_KCORE=y; do
  add "CONFIG_$s"; t 1 "CONFIG_$s refusé" --config "$W/c" --cmdline "$C"
done
# --- cas GPT acceptés par la v1 ---
for s in BLOCK=y I2C_CHARDEV=y SPI_SPIDEV=y EEPROM_AT24=y; do add "CONFIG_$s"; t 1 "GPT : CONFIG_$s refusé" --config "$W/c" --cmdline "$C"; done
{ printf '%s\n' "$base" | grep -v '^# CONFIG_MMC'; printf 'CONFIG_MMC=y\nCONFIG_MMC=n\n'; } >"$W/c"; t 1 "GPT : doublon CONFIG_MMC=y puis =n" --config "$W/c" --cmdline "$C"
add "# CONFIG_FOO is not set\n# CONFIG_FOO is not set"; t 1 "doublon d'un symbole désactivé" --config "$W/c" --cmdline "$C"
add "CONFIG_SCSI_MOD=y"; t 0 "SCSI_MOD (symbole d'aide) toléré si SCSI désactivé" --config "$W/c" --cmdline "$C"
add "CONFIG_SCSI_MOD=y\nCONFIG_SCSI=y"; t 1 "SCSI_MOD refusé si SCSI actif" --config "$W/c" --cmdline "$C"
add "CONFIG_CPU_32v7=y\n# CONFIG_IPC_CMC22x_OLD_RFS is not set"; t 0 "symboles à minuscules (noyaux 3.0 Samsung) canoniques" --config "$W/c" --cmdline "$C"
add "CONFIG_FOO=n"; t 1 "« =n » non canonique" --config "$W/c" --cmdline "$C"
add "CONFIG_FOO = y"; t 1 "ligne non canonique (espaces)" --config "$W/c" --cmdline "$C"
add "garbage"; t 1 "ligne parasite" --config "$W/c" --cmdline "$C"
printf '%s\n' "$base" | sed 's|^CONFIG_INITRAMFS_SOURCE=""|CONFIG_INITRAMFS_SOURCE="/tmp/other.cpio"|' >"$W/c"; t 1 "GPT : INITRAMFS_SOURCE non vide" --config "$W/c" --cmdline "$C"
printf '%s\n' "$base" | grep -v IKCONFIG >"$W/c"; t 1 "IKCONFIG absent (config non embarquée)" --config "$W/c" --cmdline "$C"
printf '%s\n' "$base" | grep -v DEVTMPFS >"$W/c"; t 1 "DEVTMPFS absent" --config "$W/c" --cmdline "$C"
for c in "console=tty0 ro rdinit=/init rw" "console=tty0 ro rdinit=/init panic=1 -- X" "console=tty0 ro" \
         "console=tty0 rdinit=/init" "$C ro" "$C rdinit=/init" "$C root=/dev/mmcblk0p3" "$C resume=/dev/mmcblk0p5" \
         "$C init=/bin/sh" "console=tty0 ro rdinit=/bin/sh" "$C ip=dhcp" "$C mmc_core.removable=0" \
         "$C sat.rotation=45" "$C sat.pressure_min=256" "$C sat.swap_xy=1" "$C console=\"tty0 rw\"" "$C quiet loglevel=8" \
         "console=ttyS9,115200n8 ro rdinit=/init" "$C console=tty1 console=ttyS0,115200n8" " $C" "$C  quiet"; do
  t 1 "ligne refusée : « $c »" --config "$W/ok" --cmdline "$c"
done
t 0 "ligne bornée complète acceptée" --config "$W/ok" --cmdline "console=ttyS0,115200n8 console=tty0 ro rdinit=/init quiet loglevel=4 panic=0 sat.rotation=270 sat.swap_xy sat.invert_x sat.invert_y sat.pressure_min=30"
t 1 "ajout du chargeur inconnu → STOP (liste vide tant que non inventoriée)" --config "$W/ok" --cmdline "$C" --bootloader-extra "tegrapart=recovery:1:2:800"
: >"$W/empty"; t 1 "fichier vide refusé" --config "$W/empty" --cmdline "$C"
t 2 "fichier absent → illisible" --config "$W/absent" --cmdline "$C"
# --- image réelle (synthétique ici) : profil v0 minimal, zImage, config embarquée, ramdisk, ligne ---
head -c 4096 /dev/urandom >"$W/rd"; RS=$(sha256sum "$W/rd" | cut -d' ' -f1)
mk() { out=$1; shift; python3 "$HERE/mkfakeboot.py" "$W/ok" "$W/rd" "$C" "$W/$out" --zimage-out "$W/$out.z" "$@"; }
zs() { sha256sum "$W/$1.z" | cut -d' ' -f1; }
tb() { w=$1; d=$2; img=$3; shift 3; t "$w" "$d" --config "$W/ok" --cmdline "$C" --bootimg "$W/$img" --initramfs-sha256 "$RS" --zimage-sha256 "$(zs "$img")" "$@"; }
mk boot.img
tb 0 "boot.img conforme (non final)" boot.img
BS=$(sha256sum "$W/boot.img" | cut -d' ' -f1)
tb 0 "boot.img : contrôle FINAL avec l'empreinte du manifeste" boot.img --bootimg-sha256 "$BS"
grep -q '^MANIFESTE {' "$W/log" && grep -q "$BS" "$W/log" && { echo "PASS manifeste émis (boot.img, zImage, ramdisk, config, ligne)"; pass=$((pass+1)); } || { echo "FAIL manifeste absent"; fail=$((fail+1)); }
tb 1 "boot.img : empreinte finale différente du manifeste" boot.img --bootimg-sha256 "$(printf '%064d' 1)"
t 1 "boot.img : zImage ≠ celui de la construction relue" --config "$W/ok" --cmdline "$C" --bootimg "$W/boot.img" --initramfs-sha256 "$RS" --zimage-sha256 "$(printf '%064d' 2)"
t 2 "--bootimg sans --zimage-sha256 → usage" --config "$W/ok" --cmdline "$C" --bootimg "$W/boot.img" --initramfs-sha256 "$RS"
# --- les 4 cas GPT acceptés par la v2, plus variantes ---
{ mk g1.img --extra-cmdline " rw root=/dev/mmcblk0p3"; tb 1 "GPT 1 : extra_cmdline « rw root=/dev/mmcblk0p3 »" g1.img; }
{ mk g2.img --second 128; tb 1 "GPT 2 : second_size 128 / second_addr sans charge" g2.img; }
{ mk g3.img --trailing "EXTRA-UNCHECKED-PAYLOAD"; tb 1 "GPT 3 : octets après le dernier remplissage" g3.img; }
{ printf '%s\n' "$base"; echo "CONFIG_MMC=y"; } >"$W/mmc"
{ python3 "$HERE/mkfakeboot.py" "$W/mmc" "$W/rd" "$C" "$W/g4.img" --zimage-out "$W/g4.img.z" --plain-ikconfig "$W/ok"
  tb 1 "GPT 4 : IKCONFIG conforme en clair avant un flux contenant CONFIG_MMC=y" g4.img; }
{ mk g5.img --appended-dtb; tb 1 "zImage + DTB ajouté (taille déclarée ≠ segment) → STOP" g5.img; }
python3 - "$W/boot.img" "$W/g6.img" <<'PY'
import sys; b = bytearray(open(sys.argv[1], "rb").read()); i = 64 + b[64:576].index(0) + 1; b[i:i+9] = b" rw root=" ; open(sys.argv[2], "wb").write(b)
PY
cp "$W/boot.img.z" "$W/g6.img.z"
tb 1 "ligne cachée après le NUL du champ cmdline" g6.img
python3 - "$W/boot.img" "$W/g7.img" <<'PY'
import sys; b = bytearray(open(sys.argv[1], "rb").read()); b[2000] = 0x41; open(sys.argv[2], "wb").write(b)
PY
cp "$W/boot.img.z" "$W/g7.img.z"
tb 1 "remplissage d'en-tête non nul" g7.img
{ mk g8.img --no-ikconfig; tb 1 "noyau sans configuration embarquée" g8.img; }
add "# CONFIG_SND is not set"; python3 "$HERE/mkfakeboot.py" "$W/c" "$W/rd" "$C" "$W/g9.img" --zimage-out "$W/g9.img.z"
tb 1 "noyau construit avec une AUTRE config que celle contrôlée" g9.img
t 1 "ramdisk ≠ initramfs validé" --config "$W/ok" --cmdline "$C" --bootimg "$W/boot.img" --initramfs-sha256 "$(printf '%064d' 0)" --zimage-sha256 "$(zs boot.img)"
python3 "$HERE/mkfakeboot.py" "$W/ok" "$W/rd" "$C quiet" "$W/g10.img" --zimage-out "$W/g10.img.z"
tb 1 "ligne de l'en-tête ≠ ligne contrôlée" g10.img
printf '%s\n' "$base" | grep -v KERNEL_GZIP >"$W/c"; t 1 "KERNEL_GZIP absent (compression non qualifiée)" --config "$W/c" --cmdline "$C"
echo "RÉSUMÉ kconfig_gate : $pass/$((pass+fail))"; [ $fail -eq 0 ]
