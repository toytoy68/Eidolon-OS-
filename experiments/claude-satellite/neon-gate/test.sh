#!/bin/sh
# Tests positifs et négatifs de isa_gate.py — v2 (Claude, 20/12/2026, après revue GPT 2).
# Dépendances : gcc-arm-linux-gnueabi gcc-arm-linux-gnueabihf binutils qemu-user python3
#               util-linux (setpriv) pour les tests de permissions quand on est root.
# Options :  --require-musl   l'absence de MUSL_SYSROOTS devient un échec (recette musl)
# Env     :  MUSL_SYSROOTS=<sortie de ../toolchain/build-sysroots.sh>
# Sortie non nulle si UNE attente diffère, si une fixture ne se construit pas, ou
# si un test requis est sauté.
set -eu
REQUIRE_MUSL=0; [ "${1:-}" = "--require-musl" ] && REQUIRE_MUSL=1
HERE=$(cd "$(dirname "$0")" && pwd)
GATE_PY="$HERE/isa_gate.py"
SRC="$HERE/../isa-check/fbbench.c"
W=$(mktemp -d); trap 'chmod -R u+rwX "$W" 2>/dev/null; rm -rf "$W"' EXIT; chmod 755 "$W"
pass=0; fail=0; skip=0

# ---------- fixtures (set -e : toute erreur de construction arrête tout) ----------
cat >"$W/free.c" <<'EOF'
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
printf 'int main(void){ __asm__ volatile("vmov.f64 d20, d0" ::: "d20"); return 0; }\n' >"$W/d32.c"
printf 'int main(void){ return 3; }\n' >"$W/exit3.c"

V7="-march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -marm"
arm-linux-gnueabi-gcc   -O2 -static -nostdlib -march=armv5te -mfloat-abi=soft -o "$W/free-v5" "$W/free.c" -lgcc
arm-linux-gnueabihf-gcc -O2 -static -nostdlib $V7 -o "$W/free-v7" "$W/free.c"
arm-linux-gnueabihf-gcc -O2 -static $V7 -o "$W/glibc-v7" "$SRC"
arm-linux-gnueabihf-gcc -O2 -static $V7 -o "$W/exit3" "$W/exit3.c"
arm-linux-gnueabihf-gcc -O2 -static -march=armv7-a -mfpu=neon -mfloat-abi=hard -o "$W/neon" "$W/neon.c"
arm-linux-gnueabihf-gcc -O2 -static -march=armv7-a -mfpu=vfpv3 -mfloat-abi=hard -o "$W/d32" "$W/d32.c"
arm-linux-gnueabihf-objcopy --remove-section=.ARM.attributes "$W/free-v7" "$W/noattr"
head -c 600 "$W/free-v7" >"$W/truncated"
mkdir -p "$W/initramfs/bin" "$W/initramfs/dev"
cp "$W/free-v7" "$W/initramfs/bin/ok"; echo '#!/bin/sh' >"$W/initramfs/init"
ln -s ok "$W/initramfs/bin/alias"                      # lien interne : accepté
mkdir -p "$W/initramfs-bad/bin"; cp "$W/free-v7" "$W/neon" "$W/initramfs-bad/bin/"
mkdir -p "$W/dangling"; cp "$W/free-v7" "$W/dangling/ok"; ln -s nowhere "$W/dangling/broken"
mkdir -p "$W/escape"; cp "$W/free-v7" "$W/escape/ok"; ln -s "$W/neon" "$W/escape/out"
mkdir -p "$W/opaque"; cp "$W/free-v7" "$W/opaque/ok"; gzip -c "$W/neon" >"$W/opaque/blob.gz"
mkdir -p "$W/fifo"; cp "$W/free-v7" "$W/fifo/ok"; mkfifo "$W/fifo/p"
mkdir -p "$W/perm/sub"; cp "$W/free-v7" "$W/perm/ok"; cp "$W/free-v7" "$W/perm/locked"
cp "$W/free-v7" "$W/perm/sub/hidden"
chmod -R a+rX "$W"
chmod 000 "$W/perm/locked" "$W/perm/sub"
SHA_NA=$(sha256sum "$W/noattr" | cut -d' ' -f1)
SHA_X86=$(sha256sum /bin/true | cut -d' ' -f1)
SHA_NEON=$(sha256sum "$W/neon" | cut -d' ' -f1)
echo "$SHA_NA tegra2 missing-attributes # test : objet ARM sans attributs, revu" >"$W/allow-ok"
echo "$SHA_NA armv5te missing-attributes # mauvais profil" >"$W/allow-wrongprof"
echo "$SHA_X86 tegra2 missing-attributes # tentative x86" >"$W/allow-x86"
echo "$SHA_NEON tegra2 disasm:main # tentative : ne couvre ni les tags ni __memcpy_neon" >"$W/allow-neon"
echo "$SHA_X86 tegra2 header # constat non dérogeable" >"$W/allow-bad"
printf '#!/bin/sh\necho "faux qemu" >&2\nexit 2\n' >"$W/fakeqemu"; chmod +x "$W/fakeqemu"
if [ "$(id -u)" = 0 ]; then
  command -v setpriv >/dev/null || { echo "setpriv requis en root"; exit 1; }
  ASUSER="setpriv --reuid=65534 --regid=65534 --clear-groups"
else ASUSER=""; fi

set +e
gate() { python3 "$GATE_PY" "$@"; }
expect() { # expect <code attendu> <description> <commande…>
  want=$1; desc=$2; shift 2
  "$@" >"$W/log" 2>&1; got=$?
  if [ "$got" = "$want" ]; then echo "PASS  ($got) $desc"; pass=$((pass+1))
  else echo "FAIL  attendu $want, obtenu $got : $desc"; sed 's/^/      /' "$W/log"; fail=$((fail+1)); fi
}

# ---------- statique : positifs ----------
expect 0 "tegra2 : autonome ARMv7 VFPv3-D16"                  gate --profile tegra2  "$W/free-v7"
expect 0 "armv5te : autonome ARMv5TE soft-float"              gate --profile armv5te "$W/free-v5"
expect 0 "tegra2 : initramfs conforme (lien interne)"         gate --profile tegra2  "$W/initramfs"
expect 0 "omap3 : intrinsics NEON autorisés"                  gate --profile omap3   "$W/neon"
expect 0 "tegra2 : sans attributs + dérogation scopée valide" gate --profile tegra2 --allowlist "$W/allow-ok" "$W/noattr"
# ---------- statique : négatifs ISA/ABI ----------
expect 1 "tegra2 : glibc statique (tag NEON + __memcpy_neon)" gate --profile tegra2  "$W/glibc-v7"
expect 1 "tegra2 : intrinsics NEON"                           gate --profile tegra2  "$W/neon"
expect 1 "tegra2 : registre d20 (VFPv3-D32)"                  gate --profile tegra2  "$W/d32"
expect 1 "tegra2 : ELF sans .ARM.attributes"                  gate --profile tegra2  "$W/noattr"
expect 1 "tegra2 : ELF tronqué"                               gate --profile tegra2  "$W/truncated"
expect 1 "tegra2 : ELF x86-64 (/bin/true)"                    gate --profile tegra2  /bin/true
expect 1 "armv5te : binaire ARMv7 refusé"                     gate --profile armv5te "$W/free-v7"
expect 1 "armv5te : binaire hard-float refusé"                gate --profile armv5te "$W/glibc-v7"
# ---------- liste blanche (défaut GPT n°2) ----------
expect 1 "dérogation d'un autre profil : sans effet"          gate --profile tegra2 --allowlist "$W/allow-wrongprof" "$W/noattr"
expect 1 "x86 en liste blanche : toujours refusé"             gate --profile tegra2 --allowlist "$W/allow-x86" /bin/true
expect 1 "NEON : disasm:main ne couvre ni tags ni libc"       gate --profile tegra2 --allowlist "$W/allow-neon" "$W/neon"
expect 2 "liste blanche à constat non dérogeable : rejetée"   gate --profile tegra2 --allowlist "$W/allow-bad" /bin/true
# ---------- parcours fail-closed (défaut GPT n°1) ----------
expect 1 "initramfs contenant un ELF NEON"                    gate --profile tegra2 "$W/initramfs-bad"
expect 1 "lien symbolique cassé"                              gate --profile tegra2 "$W/dangling"
expect 1 "lien symbolique sortant de la racine"               gate --profile tegra2 "$W/escape"
expect 1 "archive opaque (gzip) non extraite"                 gate --profile tegra2 "$W/opaque"
expect 1 "FIFO dans l'arborescence"                           gate --profile tegra2 "$W/fifo"
expect 1 "fichier + sous-dossier illisibles (UID 65534)"      $ASUSER python3 "$GATE_PY" --profile tegra2 "$W/perm"
expect 1 "chemin inexistant"                                  gate --profile tegra2 "$W/nope"
expect 1 "aucun ELF trouvé"                                   gate --profile tegra2 "$W/initramfs/init"
expect 2 "outil manquant"                                     env PATH=/nonexistent /usr/bin/python3 "$GATE_PY" --profile tegra2 "$W/free-v7"
# ---------- QEMU (défaut GPT n°3) : le signal SIGILL est exigé ----------
expect 0 "qemu tegra2 : NEON → SIGILL (signal vérifié)"       gate --profile tegra2  --run-qemu "$W/neon" --expect sigill
expect 1 "qemu tegra2 : NEON attendu ok → contraire"          gate --profile tegra2  --run-qemu "$W/neon" --expect ok
expect 0 "qemu tegra2 : autonome VFPv3-D16 s'exécute"         gate --profile tegra2  --run-qemu "$W/free-v7" --expect ok
expect 0 "qemu tegra2 : glibc statique s'exécute (ifunc)"     gate --profile tegra2  --run-qemu "$W/glibc-v7" --expect ok
expect 0 "qemu armv5te : autonome ARMv5TE s'exécute"          gate --profile armv5te --run-qemu "$W/free-v5" --expect ok
expect 0 "qemu armv5te : binaire ARMv7 → SIGILL"              gate --profile armv5te --run-qemu "$W/free-v7" --expect sigill
expect 3 "qemu : sortie 3 du programme ≠ SIGILL"              gate --profile tegra2  --run-qemu "$W/exit3" --expect sigill
expect 2 "faux qemu sortant 2 ≠ SIGILL (erreur d'outil)"      gate --profile tegra2  --run-qemu "$W/neon" --expect sigill --qemu-bin "$W/fakeqemu"
expect 2 "qemu introuvable"                                   gate --profile tegra2  --run-qemu "$W/neon" --expect sigill --qemu-bin /nonexistent
# ---------- musl (sysroots de ../toolchain/build-sysroots.sh) ----------
if [ -n "${MUSL_SYSROOTS:-}" ]; then
  S5="$MUSL_SYSROOTS/armv5te"; S7="$MUSL_SYSROOTS/armv7-d16"
  H5=$(sha256sum "$S5/lib/libc.a" | cut -d' ' -f1); H7=$(sha256sum "$S7/lib/libc.a" | cut -d' ' -f1)
  if "$S5/bin/musl-cc" -O2 -o "$W/musl-v5" "$SRC" && "$S7/bin/musl-cc" -O2 -o "$W/musl-v7" "$SRC"; then
    expect 0 "tegra2 : fbbench musl armv7-d16"                 gate --profile tegra2 "$W/musl-v7"
    expect 0 "qemu tegra2 : fbbench musl s'exécute"            gate --profile tegra2 --run-qemu "$W/musl-v7" --expect ok
    expect 1 "armv5te : musl sans référence (atomiques v6/v7 signalées)" gate --profile armv5te "$W/musl-v5"
    expect 0 "armv5te : musl + libc.a de référence (aiguillage vérifié)" gate --profile armv5te --musl-rt-libc "$S5/lib/libc.a" --musl-rt-sha256 "$H5" "$W/musl-v5"
    expect 2 "armv5te : référence sans empreinte refusée"      gate --profile armv5te --musl-rt-libc "$S5/lib/libc.a" "$W/musl-v5"
    expect 2 "armv5te : empreinte ne correspondant pas"        gate --profile armv5te --musl-rt-libc "$S5/lib/libc.a" --musl-rt-sha256 "$H7" "$W/musl-v5"
    expect 2 "armv5te : référence armv7 refusée"               gate --profile armv5te --musl-rt-libc "$S7/lib/libc.a" --musl-rt-sha256 "$H7" "$W/musl-v5"
    expect 2 "tegra2 : dérogation musl interdite hors armv5te"  gate --profile tegra2 --musl-rt-libc "$S5/lib/libc.a" --musl-rt-sha256 "$H5" "$W/musl-v7"
    expect 1 "armv5te : binaire armv7 malgré la référence"     gate --profile armv5te --musl-rt-libc "$S5/lib/libc.a" --musl-rt-sha256 "$H5" "$W/musl-v7"
    expect 0 "qemu armv5te : fbbench musl s'exécute (kuser helpers)" gate --profile armv5te --run-qemu "$W/musl-v5" --expect ok
  else
    echo "FAIL  construction musl"; fail=$((fail+1))
  fi
else
  skip=$((skip+7)); echo "SAUTÉ musl (MUSL_SYSROOTS non défini) — ce n'est pas un succès"
  [ $REQUIRE_MUSL = 1 ] && { echo "FAIL  --require-musl sans MUSL_SYSROOTS"; fail=$((fail+1)); }
fi

echo "RÉSUMÉ : exécutés=$((pass+fail)) réussis=$pass échoués=$fail sautés=$skip"
[ $fail -eq 0 ] || exit 1
exit 0
