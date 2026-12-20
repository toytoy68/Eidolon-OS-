#!/bin/sh
# Tests positifs et négatifs de isa_gate.py (Claude, 20/12/2026).
# Dépendances : gcc-arm-linux-gnueabi gcc-arm-linux-gnueabihf binutils qemu-user python3
# Optionnel : MUSL_ROOT=<racine extraite de musl-dev:armhf> pour le test musl.
# Sortie non nulle si UN SEUL résultat diffère de l'attendu.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
GATE="python3 $HERE/isa_gate.py"
SRC="$HERE/../isa-check/fbbench.c"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
fail=0
expect() { # expect <code attendu> <description> <commande…>
  want=$1; desc=$2; shift 2
  "$@" >"$W/log" 2>&1; got=$?
  if [ "$got" = "$want" ]; then echo "PASS  ($got) $desc"
  else echo "FAIL  attendu $want, obtenu $got : $desc"; sed 's/^/      /' "$W/log"; fail=1; fi
}

# --- artefacts de test ---
cat >"$W/free.c" <<'EOF'
/* binaire autonome sans libc : calcule en flottant puis exit(0) */
volatile double x = 1.5;
void _start(void) {
  double y = x * 2.0; int code = (y == 3.0) ? 0 : 1;
  register int r0 __asm__("r0") = code; register int r7 __asm__("r7") = 1;
  __asm__ volatile("svc 0" :: "r"(r0), "r"(r7)); for (;;) ;
}
EOF
cat >"$W/neon.c" <<'EOF'
#include <arm_neon.h>
#include <stdio.h>
int main(void){ volatile float a[4]={1,2,3,4}; float32x4_t v=vld1q_f32((const float*)a);
  v=vaddq_f32(v,v); float o[4]; vst1q_f32(o,v); printf("%f\n",o[3]); return 0; }
EOF
cat >"$W/d32.c" <<'EOF'
int main(void){ __asm__ volatile("vmov.f64 d20, d0" ::: "d20"); return 0; }
EOF

V7="-march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -marm"
arm-linux-gnueabi-gcc   -O2 -static -nostdlib -march=armv5te -mfloat-abi=soft -o "$W/free-v5" "$W/free.c" -lgcc
arm-linux-gnueabihf-gcc -O2 -static -nostdlib $V7 -o "$W/free-v7" "$W/free.c"
arm-linux-gnueabihf-gcc -O2 -static $V7 -o "$W/glibc-v7" "$SRC"
arm-linux-gnueabihf-gcc -O2 -static -march=armv7-a -mfpu=neon -mfloat-abi=hard -o "$W/neon" "$W/neon.c"
arm-linux-gnueabihf-gcc -O2 -static -march=armv7-a -mfpu=vfpv3 -mfloat-abi=hard -o "$W/d32" "$W/d32.c"
arm-linux-gnueabihf-objcopy --remove-section=.ARM.attributes "$W/free-v7" "$W/noattr"
head -c 600 "$W/free-v7" >"$W/truncated"
mkdir -p "$W/initramfs/bin"; cp "$W/free-v7" "$W/initramfs/bin/ok"; echo '#!/bin/sh' >"$W/initramfs/init"
mkdir -p "$W/initramfs-bad/bin"; cp "$W/free-v7" "$W/neon" "$W/initramfs-bad/bin/"
SHA=$(sha256sum "$W/noattr" | cut -d' ' -f1); echo "$SHA  # test : objet sans attributs, revu" >"$W/allow"

# --- attentes statiques ---
expect 0 "tegra2 : autonome ARMv7 VFPv3-D16"            $GATE --profile tegra2  "$W/free-v7"
expect 0 "armv5te : autonome ARMv5TE soft-float"        $GATE --profile armv5te "$W/free-v5"
expect 0 "tegra2 : répertoire initramfs conforme"       $GATE --profile tegra2  "$W/initramfs"
expect 1 "tegra2 : glibc statique (tag NEON + __memcpy_neon)" $GATE --profile tegra2 "$W/glibc-v7"
expect 1 "tegra2 : intrinsics NEON"                     $GATE --profile tegra2  "$W/neon"
expect 0 "omap3 : intrinsics NEON autorisés"            $GATE --profile omap3   "$W/neon"
expect 1 "tegra2 : registre d20 (VFPv3-D32)"            $GATE --profile tegra2  "$W/d32"
expect 1 "tegra2 : ELF sans .ARM.attributes"            $GATE --profile tegra2  "$W/noattr"
expect 0 "tegra2 : même ELF en liste blanche justifiée" $GATE --profile tegra2 --allowlist "$W/allow" "$W/noattr"
expect 1 "tegra2 : ELF tronqué"                         $GATE --profile tegra2  "$W/truncated"
expect 1 "tegra2 : ELF x86-64 (/bin/true)"              $GATE --profile tegra2  /bin/true
expect 1 "armv5te : binaire ARMv7 refusé"               $GATE --profile armv5te "$W/free-v7"
expect 1 "tegra2 : initramfs contenant un ELF NEON"     $GATE --profile tegra2  "$W/initramfs-bad"
expect 1 "tegra2 : aucun ELF trouvé"                    $GATE --profile tegra2  "$W/initramfs/init"
expect 2 "outil manquant → code 2"                      env PATH=/nonexistent /usr/bin/python3 "$HERE/isa_gate.py" --profile tegra2 "$W/free-v7"

# --- attentes dynamiques (QEMU user ; CPU Tegra 2 = cortex-a9 sans D32 ni NEON) ---
expect 1 "qemu tegra2 : binaire NEON → SIGILL"          $GATE --profile tegra2  --run-qemu "$W/neon"
expect 0 "qemu tegra2 : autonome VFPv3-D16 s'exécute"   $GATE --profile tegra2  --run-qemu "$W/free-v7"
expect 0 "qemu tegra2 : glibc statique s'exécute (ifunc choisit la variante non NEON)" $GATE --profile tegra2 --run-qemu "$W/glibc-v7"
expect 0 "qemu armv5te : autonome ARMv5TE s'exécute"    $GATE --profile armv5te --run-qemu "$W/free-v5"
expect 1 "qemu armv5te : binaire ARMv7 → refus CPU"     $GATE --profile armv5te --run-qemu "$W/free-v7"

# --- musl armhf (optionnel, explicite) ---
if [ -n "${MUSL_ROOT:-}" ]; then
  L="$MUSL_ROOT/usr/lib/arm-linux-musleabihf"; I="$MUSL_ROOT/usr/include/arm-linux-musleabihf"
  arm-linux-gnueabihf-gcc -O2 -static $V7 -nostdinc -isystem "$I" \
    -isystem "$(arm-linux-gnueabihf-gcc -print-file-name=include)" -nostdlib \
    "$L/crt1.o" "$L/crti.o" "$SRC" -Wl,--start-group "$L/libc.a" \
    "$(arm-linux-gnueabihf-gcc -print-libgcc-file-name)" -Wl,--end-group "$L/crtn.o" -o "$W/musl-v7"
  expect 0 "tegra2 : fbbench lié statiquement à musl armhf" $GATE --profile tegra2 "$W/musl-v7"
  expect 0 "qemu tegra2 : fbbench musl s'exécute"           $GATE --profile tegra2 --run-qemu "$W/musl-v7"
else
  echo "NON TESTÉ : musl (MUSL_ROOT non défini) — ce n'est pas un succès"
fi

[ $fail -eq 0 ] && echo "RÉSULTAT : toutes les attentes vérifiées" || echo "RÉSULTAT : ÉCHEC"
exit $fail
