#!/bin/sh
# Construit fbbench pour ARMv5TE (soft-float EABI) et ARMv7-A VFPv3-D16 sans NEON,
# vérifie les attributs ELF et exécute sous QEMU user. Aucun accès matériel.
# Dépendances (Ubuntu) : gcc-arm-linux-gnueabi gcc-arm-linux-gnueabihf qemu-user binutils
set -eu
cd "$(dirname "$0")"
SRC=fbbench.c
arm-linux-gnueabi-gcc   -O2 -static -march=armv5te -mfloat-abi=soft -o fbbench-armv5te $SRC
arm-linux-gnueabihf-gcc -O2 -static -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -marm -o fbbench-armv7-noneon $SRC
arm-linux-gnueabihf-gcc -O2 -c -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -marm -o fbbench-armv7-noneon.o $SRC
for b in fbbench-armv5te fbbench-armv7-noneon; do
  echo "== $b"; readelf -A $b | grep -E 'Tag_CPU_arch:|Tag_FP_arch|Tag_Advanced_SIMD|Tag_ABI_VFP_args' || true
done
echo "== instructions NEON dans le code applicatif (objet seul, hors libc) :"
if arm-linux-gnueabihf-objdump -d fbbench-armv7-noneon.o | grep -E '\s(vld1|vst1|vdup|vmov\.i|vadd\.i|vorr)\s' ; then
  echo "ECHEC : NEON présent"; exit 1; else echo "aucune (OK)"; fi
echo "== NEON dans le binaire statique complet (libc incluse) :"
arm-linux-gnueabihf-objdump -d fbbench-armv7-noneon | grep -E '^[0-9a-f]+ <__[a-z_]*neon' || echo "aucune fonction *neon*"
echo "(Constat 20/12/2026 : la glibc statique Ubuntu armhf apporte __memcpy_neon, choisi par ifunc"
echo " selon HWCAP, et marque l'ELF Tag_Advanced_SIMD_arch: NEONv1. Pour Tegra 2, préférer une"
echo " libc construite pour vfpv3-d16 (musl) et refuser tout ELF marqué NEON en CI.)"
echo "== QEMU arm926 (ARMv5TEJ)"; qemu-arm -cpu arm926 ./fbbench-armv5te 5
echo "== QEMU cortex-a9 (ARMv7, émulé AVEC NEON : ne prouve que l'exécution)"; qemu-arm -cpu cortex-a9 ./fbbench-armv7-noneon 5
echo "== QEMU Tegra 2 émulé (cortex-a9,vfp-d32=off,neon=off) — ajouté après revue GPT"
qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off ./fbbench-armv7-noneon 5
echo "(La glibc s'exécute ici : l'ifunc choisit la variante non NEON. Le tag ELF NEON reste"
echo " un motif de rejet dans le profil strict ; voir ../neon-gate/ pour la barrière CI.)"
