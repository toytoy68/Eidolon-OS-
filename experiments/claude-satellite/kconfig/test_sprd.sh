#!/bin/sh
# Tests du profil « sprd » de kconfig_gate (SM-T560 : v0 + dt.img SPRD) — Claude, 25/12/2026.
# Images SYNTHÉTIQUES : faux zImage de mkfakeboot.py, DTB fabriqués par sprd_dt.fdt_build,
# image assemblée par kernel-t560/mkrecovery_t560.py puis altérée octet par octet.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); G="python3 $HERE/kconfig_gate.py"; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
MK="python3 $HERE/../kernel-t560/mkrecovery_t560.py"
cat >"$W/ok" <<'EOF'
CONFIG_ARM=y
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
# CONFIG_MMC is not set
# CONFIG_BLOCK is not set
EOF
C="console=tty0 ro rdinit=/init sat.rotation=90 sat.fbpan"
head -c 4096 /dev/urandom >"$W/rd"; RS=$(sha256sum "$W/rd" | cut -d' ' -f1)
python3 "$HERE/mkfakeboot.py" "$W/ok" "$W/rd" "$C" "$W/v0.img" --zimage-out "$W/z" >/dev/null
ZS=$(sha256sum "$W/z" | cut -d' ' -f1)
# DTB synthétiques : racine avec sprd,sc-id, /chosen avec bootargs d'usine
python3 - "$W" "$HERE" <<'PY'
import struct, sys
sys.path.insert(0, sys.argv[2]); import sprd_dt as s
for rev in (9, 10, 11):
    toks = [(s.BEGIN, ""), (s.PROP, "model", b"Spreadtrum SP7730G board\0"),
            (s.PROP, "sprd,sc-id", struct.pack(">3I", 8830, rev, 0x20000)),
            (s.BEGIN, "chosen"), (s.PROP, "bootargs", b"init=/init root=/dev/ram0 rw\0"), (s.END,),
            (s.END,), (s.FEND,)]
    open("%s/rev%02d.dtb" % (sys.argv[1], rev), "wb").write(s.fdt_build((0, 0), [(0x9EA30000, 12288000)], toks))
PY
$MK "$W/z" "$W/rd" "$C" "$W/ok.img" "$W"/rev*.dtb >/dev/null || { echo "FAIL assemblage"; exit 1; }
pass=0; fail=0
t() { want=$1; desc=$2; img=$3; shift 3
  $G --config "$W/ok" --cmdline "$C" --bootimg "$W/$img" --initramfs-sha256 "$RS" --zimage-sha256 "$ZS" "$@" >"$W/log" 2>&1; got=$?
  if [ $got = $want ]; then echo "PASS ($got) $desc"; pass=$((pass+1)); else echo "FAIL attendu $want obtenu $got : $desc"; sed 's/^/   /' "$W/log"; fail=$((fail+1)); fi; }
mut() { python3 - "$W/ok.img" "$W/$1" "$2" <<'PY'
import struct, sys
b = bytearray(open(sys.argv[1], "rb").read()); op = sys.argv[3]
ks, _, rs, _, ss, sa, _, ps, dts, _ = struct.unpack_from("<10I", b, 8)
pg = lambda n: (n + ps - 1) // ps * ps
d = ps + pg(ks) + pg(rs)                      # début du dt.img
if op == "dtsize0":   struct.pack_into("<I", b, 40, 0)
elif op == "osv":     struct.pack_into("<I", b, 44, 1)
elif op == "second":  struct.pack_into("<I", b, 24, 16)
elif op == "raddr":   struct.pack_into("<I", b, 20, 0x02000000)
elif op == "saddr":   struct.pack_into("<I", b, 28, 0x00E00000)
elif op == "magic":   b[d:d + 4] = b"QCDT"
elif op == "version": struct.pack_into("<I", b, d + 4, 2)
elif op == "chip":    struct.pack_into("<I", b, d + 12, 8810)
elif op == "duprev":  struct.pack_into("<I", b, d + 12 + 20 + 4, struct.unpack_from("<I", b, d + 12 + 4)[0])
elif op == "hidden":  b[d + 2047] = 1          # octet caché dans le remplissage de la table
elif op == "tail":    o, n = struct.unpack_from("<2I", b, d + 12 + 12); b[d + o + n - 1] = 1   # fin du remplissage du 1er DTB
elif op == "bootargs":
    i = b.find(b"console=tty0 ro rdinit=/init", d); b[i + 8] = ord("1")      # tty0 → tty1 dans un DTB
elif op == "initrd":
    i = b.find(struct.pack(">I", 0x85500000 + 4096), d); b[i + 3] ^= 0x10     # fin d'initrd ≠ taille du ramdisk
elif op == "after":   b += b"\0" * ps
elif op == "pad":     b[d - 1] = 7            # remplissage entre ramdisk et dt.img
open(sys.argv[2], "wb").write(bytes(b))
PY
}
t 0 "image sprd conforme (3 révisions, bootargs = ligne)" ok.img --profile sprd
t 1 "même image refusée par le profil v0 minimal" ok.img
t 0 "contrôle final avec l'empreinte du manifeste" ok.img --profile sprd --bootimg-sha256 "$(sha256sum "$W/ok.img" | cut -d' ' -f1)"
t 1 "contrôle final : empreinte différente" ok.img --profile sprd --bootimg-sha256 "$(printf '%064d' 0)"
for m in dtsize0:"dt_size nul" osv:"mot suivant dt_size non nul" second:"seconde charge" raddr:"adresse du ramdisk hors profil" saddr:"second_addr inattendu" \
         magic:"magique QCDT au lieu de SPRD" version:"version dt.img 2" chip:"puce ≠ 8830" duprev:"révision en double" \
         hidden:"octet caché dans la table" tail:"octet non nul après un DTB" bootargs:"bootargs d'un DTB ≠ ligne" initrd:"linux,initrd-end ≠ taille exacte du ramdisk" \
         after:"page en trop après dt.img" pad:"remplissage non nul avant dt.img"; do
  op=${m%%:*}; desc=${m#*:}; mut "$op.img" "$op"; t 1 "$desc" "$op.img" --profile sprd
done
$G --config "$W/ok" --cmdline "$C" --profile sprd >"$W/log" 2>&1; [ $? = 2 ] && { echo "PASS (2) --profile sprd sans --bootimg refusé"; pass=$((pass+1)); } || { echo "FAIL --profile sans --bootimg"; fail=$((fail+1)); }
$MK "$W/z" "$W/rd" "$C" "$W/x.img" "$W/rev10.dtb" "$W/rev10.dtb" >/dev/null 2>&1 && { echo "FAIL assemblage avec doublon accepté"; fail=$((fail+1)); } || { echo "PASS assemblage refusé : révision en double"; pass=$((pass+1)); }
echo "RÉSUMÉ profil sprd : $pass/$((pass+fail))"; [ $fail -eq 0 ]
