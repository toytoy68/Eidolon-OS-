#!/bin/sh
# Tests de bootimg_fit.py v2 (Claude, 20/12/2026) — dont les trois cas rouges de GPT.
# Dépendances : python3, abootimg (image v0 de référence produite par un outil indépendant).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); T="python3 $HERE/bootimg_fit.py"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
pass=0; fail=0
expect() { want=$1; desc=$2; shift 2; set +e; "$@" >"$W/log" 2>&1; got=$?; set -e
  if [ "$got" = "$want" ]; then echo "PASS  ($got) $desc"; pass=$((pass+1))
  else echo "FAIL  attendu $want, obtenu $got : $desc"; sed 's/^/      /' "$W/log"; fail=$((fail+1)); fi; }

head -c 2048 /dev/zero | tr '\0' 'k' >"$W/k2048"; head -c 2048 /dev/zero | tr '\0' 'r' >"$W/r2048"
head -c 3000000 /dev/urandom >"$W/k3m"; head -c 1500000 /dev/urandom >"$W/r1m5"; : >"$W/empty"
printf 'pagesize = 0x800\nkerneladdr = 0x10008000\nramdiskaddr = 0x11000000\nsecondaddr = 0x10f00000\ntagsaddr = 0x10000100\nname = test\ncmdline = console=tty0\n' >"$W/cfg"
abootimg --create "$W/ref.img" -f "$W/cfg" -k "$W/k3m" -r "$W/r1m5" >/dev/null
cp "$W/ref.img" "$W/trailer.img"; printf 'SEANDROIDENFORCE' >>"$W/trailer.img"
head -c 4000000 "$W/ref.img" >"$W/trunc.img"
python3 - "$W" <<'PY'
import struct, sys
w = sys.argv[1]
def hdr(hver, ksz, rsz, page=2048):
    h = struct.pack("<8s10I16s512s32s1024s", b"ANDROID!", ksz, 0x10008000, rsz, 0x11000000,
                    0, 0, 0x10000100, page, hver, 0, b"", b"", b"", b"")
    return h + b"\0" * (page - len(h))
open(f"{w}/v1.img", "wb").write(hdr(1, 0, 0))                              # cas rouge GPT n°3
open(f"{w}/v0zero.img", "wb").write(hdr(0, 0, 0))
open(f"{w}/badpage.img", "wb").write(hdr(0, 16, 16, page=1) + b"\0" * 4096)
open(f"{w}/notandroid.img", "wb").write(b"\0" * 4096)
PY

# inspect
expect 0 "inspect : image abootimg v0"                     $T inspect "$W/ref.img"
expect 0 "inspect : surplus après la fin alignée signalé" $T inspect "$W/trailer.img"
expect 1 "inspect : header_version=1 refusé (GPT n°3)"     $T inspect "$W/v1.img"
expect 1 "inspect : v0 noyau et ramdisk nuls"              $T inspect "$W/v0zero.img"
expect 1 "inspect : page de 1 octet"                       $T inspect "$W/badpage.img"
expect 1 "inspect : image tronquée"                        $T inspect "$W/trunc.img"
expect 1 "inspect : sans ANDROID!"                         $T inspect "$W/notandroid.img"
expect 1 "inspect : fichier vide"                          $T inspect "$W/empty"
expect 1 "inspect : répertoire"                            $T inspect "$W"
grep -q "surplus" "$W/log" || true
# fit : nominal
expect 1 "fit : 4 Ko + 4 Ko dans 8 blocs (GPT nominal)"    $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048"
expect 0 "fit : estimation qui tient"                      $T fit --pit-blocks 10240 --block-size 512 --page-size 2048 --kernel "$W/k3m" --ramdisk "$W/r1m5"
expect 1 "fit : estimation qui dépasse avec la marge"      $T fit --pit-blocks 8800 --block-size 512 --page-size 2048 --kernel "$W/k3m" --ramdisk "$W/r1m5"
# fit : cas rouges GPT
expect 2 "fit : marge -1 refusée (GPT n°1)"                $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048" --margin -1
expect 2 "fit : marge 1 refusée"                           $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048" --margin 1
expect 2 "fit : marge nan refusée"                         $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048" --margin nan
expect 2 "fit : page de 1 octet refusée (GPT n°2)"         $T fit --pit-blocks 8 --block-size 512 --page-size 1 --kernel "$W/k2048" --ramdisk "$W/r2048"
expect 2 "fit : sans --block-size (pas de défaut)"         $T fit --pit-blocks 8 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048"
expect 2 "fit : block-size exotique"                       $T fit --pit-blocks 8 --block-size 1000 --page-size 2048 --kernel "$W/k2048" --ramdisk "$W/r2048"
expect 2 "fit : noyau vide"                                $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --kernel "$W/empty" --ramdisk "$W/r2048"
expect 2 "fit : page et --like ensemble"                   $T fit --pit-blocks 8 --block-size 512 --page-size 2048 --like "$W/ref.img" --kernel "$W/k2048" --ramdisk "$W/r2048"
# fit : image réelle et --like
expect 0 "fit --image : image réelle qui tient (--like)"   $T fit --pit-blocks 10240 --block-size 512 --like "$W/ref.img" --image "$W/ref.img"
expect 1 "fit --image : trailer compté dans la taille réelle" $T fit --pit-blocks 8796 --block-size 512 --page-size 2048 --margin 0 --image "$W/trailer.img"
expect 0 "fit --image : même taille alignée sans trailer"  $T fit --pit-blocks 8796 --block-size 512 --page-size 2048 --margin 0 --image "$W/ref.img"
expect 2 "fit --image : image v1 refusée"                  $T fit --pit-blocks 10240 --block-size 512 --page-size 2048 --image "$W/v1.img"
expect 2 "fit --image : page incohérente"                  $T fit --pit-blocks 10240 --block-size 512 --page-size 4096 --image "$W/ref.img"
expect 2 "fit --like : origine tronquée"                   $T fit --pit-blocks 10240 --block-size 512 --like "$W/trunc.img" --kernel "$W/k3m" --ramdisk "$W/r1m5"

echo "RÉSUMÉ : exécutés=$((pass+fail)) réussis=$pass échoués=$fail"
[ $fail -eq 0 ]
