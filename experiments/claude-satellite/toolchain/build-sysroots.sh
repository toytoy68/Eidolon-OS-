#!/bin/sh
# build-sysroots.sh — sysroots musl statiques pour Eidolon Satellite OS (Claude, 20/12/2026).
#
# Construit, depuis l'archive amont de musl VÉRIFIÉE (empreinte épinglée +
# signature OpenPGP amont), deux sysroots :
#   armv5te       : ARM926EJ-S (RK2808/RK2818), soft-float EABI, sans VFP
#   armv7-d16     : Cortex-A9 Tegra 2 / Cortex-A8 OMAP3, hard-float VFPv3-D16, sans NEON
#   armv7-d16-compat : même ISA, + correctif 0001 (pointeur de thread choisi à
#                   l'exécution : TPIDRURO s'il est entretenu, sinon kuser get_tls),
#                   pour les noyaux 2.6.2x sans HWCAP_TLS (Archos A70S, 30/12/2026)
# et un compilateur enveloppe `bin/musl-cc` par sysroot.
#
# Compilateurs : GCC croisés Ubuntu (gcc-arm-linux-gnueabi, gcc-arm-linux-gnueabihf),
# utilisés seulement comme compilateurs « nus » : ni leurs en-têtes ni leur glibc
# ne sont utilisés (-nostdinc -nostdlib) ; seule libgcc est liée.
#
# Usage : build-sysroots.sh MUSL_TARBALL MUSL_ASC SIGNING_KEY_ASC OUTDIR
#   (sources obtenues par `apt-get source --download-only musl` sur Ubuntu 24.04 :
#    musl_1.2.4.orig.tar.gz, musl_1.2.4.orig.tar.gz.asc, debian/upstream/signing-key.asc)
# Reproductibilité : SOURCE_DATE_EPOCH fixé, chemins remappés ; `--check-repro`
# reconstruit et compare les empreintes des archives libc.a SEULEMENT (pas de la
# chaîne GCC, qui est celle des paquets Ubuntu). OUTDIR : absolu, neuf ou vide.
set -eu
MUSL_VERSION=1.2.4
MUSL_SHA256=7a35eae33d5372a7c0da1188de798726f68825513b7ae3ebe97aaaa52114f039
MUSL_KEY_FPR=836489290BB6B70F99FFDA0556BCDB593020450F
export SOURCE_DATE_EPOCH=1683000000 LC_ALL=C TZ=UTC

CHECK_REPRO=0
if [ "${1:-}" = "--check-repro" ]; then CHECK_REPRO=1; shift; fi
[ $# -eq 4 ] || { echo "usage: $0 [--check-repro] MUSL_TARBALL MUSL_ASC SIGNING_KEY_ASC OUTDIR" >&2; exit 2; }
TARBALL=$1; ASC=$2; KEY=$3; OUT=$4
case "$OUT" in /*) ;; *) echo "OUTDIR doit être un chemin absolu" >&2; exit 2 ;; esac
if [ -e "$OUT" ] && [ -n "$(ls -A "$OUT" 2>/dev/null)" ]; then
  echo "OUTDIR doit être neuf ou vide : $OUT" >&2; exit 2
fi
for t in sha256sum gpg gpgv make tar patch arm-linux-gnueabi-gcc arm-linux-gnueabihf-gcc; do
  command -v $t >/dev/null || { echo "outil manquant : $t" >&2; exit 2; }
done

# 1. Vérification de l'archive
echo "$MUSL_SHA256  $TARBALL" | sha256sum -c - >/dev/null || { echo "ÉCHEC : empreinte musl" >&2; exit 1; }
G=$(mktemp -d); trap 'rm -rf "$G"' EXIT
gpg --homedir "$G" --quiet --import "$KEY" 2>/dev/null
FPR=$(gpg --homedir "$G" --with-colons --fingerprint | awk -F: '/^fpr/{print $10; exit}')
[ "$FPR" = "$MUSL_KEY_FPR" ] || { echo "ÉCHEC : clé inattendue ($FPR)" >&2; exit 1; }
gpg --homedir "$G" --export "$MUSL_KEY_FPR" >"$G/k.gpg"
gpgv --keyring "$G/k.gpg" "$ASC" "$TARBALL" 2>/dev/null || { echo "ÉCHEC : signature musl" >&2; exit 1; }
echo "musl $MUSL_VERSION : empreinte et signature amont vérifiées (clé $MUSL_KEY_FPR)"

HERE=$(cd "$(dirname "$0")" && pwd)
build_one() { # build_one NOM CC TARGET CFLAGS DEST [CORRECTIF]
  name=$1; cc=$2; target=$3; cflags=$4; dest=$5; pf=${6:-}
  b="$G/build-$name"; rm -rf "$b"; mkdir -p "$b"
  tar -xzf "$TARBALL" -C "$b" --strip-components=1
  if [ -n "$pf" ]; then patch -s -p1 -d "$b" <"$pf" || { echo "ÉCHEC : correctif $pf" >&2; exit 1; }; fi
  ( cd "$b"
    CC="$cc" CROSS_COMPILE="${cc%gcc}" CFLAGS="$cflags -O2 -ffile-prefix-map=$b=/musl" \
      ./configure --target="$target" --prefix=/ --disable-shared >"$b.log" 2>&1
    make -j"$(nproc)" >>"$b.log" 2>&1 || { tail -20 "$b.log" >&2; exit 1; }
    make DESTDIR="$dest" install >>"$b.log" 2>&1 ) || exit 1
  rm -f "$dest/lib/ld-musl"* 2>/dev/null || true
  mkdir -p "$dest/bin"
  libgcc=$("$cc" $cflags -print-libgcc-file-name)
  gccinc=$("$cc" -print-file-name=include)
  cat >"$dest/bin/musl-cc" <<EOF
#!/bin/sh
# enveloppe générée par build-sysroots.sh — profil $name, musl $MUSL_VERSION
R=\$(cd "\$(dirname "\$0")/.." && pwd)
case " \$* " in *" -c "*|*" -S "*|*" -E "*) exec $cc $cflags -nostdinc -isystem "\$R/include" -isystem $gccinc "\$@" ;; esac
exec $cc $cflags -static -nostdinc -isystem "\$R/include" -isystem $gccinc -nostdlib \\
  "\$R/lib/crt1.o" "\$R/lib/crti.o" "\$@" -Wl,--start-group "\$R/lib/libc.a" $libgcc -Wl,--end-group "\$R/lib/crtn.o"
EOF
  chmod +x "$dest/bin/musl-cc"
  sha256sum "$dest/lib/libc.a" | cut -d' ' -f1
}

mkdir -p "$OUT"
V5_FLAGS="-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -marm"
V7_FLAGS="-march=armv7-a -mtune=cortex-a9 -mfpu=vfpv3-d16 -mfloat-abi=hard -marm"
# compat : -mtp=soft, sinon GCC lit TPIDRURO EN LIGNE pour chaque variable __thread
# du programme (constaté sur l'A70S : test à fils en SIGSEGV, 30/12/2026)
V7C_FLAGS="$V7_FLAGS -mtp=soft"
H5=$(build_one armv5te   arm-linux-gnueabi-gcc   arm-linux-musleabi   "$V5_FLAGS" "$OUT/armv5te")
H7=$(build_one armv7-d16 arm-linux-gnueabihf-gcc arm-linux-musleabihf "$V7_FLAGS" "$OUT/armv7-d16")
P7C="$HERE/0001-eidolon-armv7-tp-runtime.patch"
H7C=$(build_one armv7-d16-compat arm-linux-gnueabihf-gcc arm-linux-musleabihf "$V7C_FLAGS" "$OUT/armv7-d16-compat" "$P7C")
{
  echo "musl=$MUSL_VERSION sha256=$MUSL_SHA256 key=$MUSL_KEY_FPR"
  echo "SOURCE_DATE_EPOCH=$SOURCE_DATE_EPOCH"
  arm-linux-gnueabi-gcc --version | head -1; arm-linux-gnueabihf-gcc --version | head -1
  arm-linux-gnueabihf-ld --version | head -1
  echo "--- fichiers consommés (sha256)"
  sha256sum "$TARBALL" "$ASC" "$KEY"
  echo "--- paquets de la chaîne (dpkg)"
  dpkg-query -W -f='${Package}=${Version}\n' gcc-arm-linux-gnueabi gcc-arm-linux-gnueabihf \
    binutils-arm-linux-gnueabi binutils-arm-linux-gnueabihf libgcc-13-dev-armel-cross \
    libgcc-13-dev-armhf-cross 2>/dev/null || echo "(dpkg-query indisponible)"
  echo "armv5te   libc.a sha256=$H5 flags=$V5_FLAGS"
  echo "armv7-d16 libc.a sha256=$H7 flags=$V7_FLAGS"
  echo "armv7-d16-compat libc.a sha256=$H7C flags=$V7C_FLAGS correctif=$(sha256sum "$P7C" | cut -d' ' -f1)"
} | tee "$OUT/MANIFEST.txt"

if [ $CHECK_REPRO = 1 ]; then
  R5=$(build_one armv5te   arm-linux-gnueabi-gcc   arm-linux-musleabi   "$V5_FLAGS" "$G/repro5")
  R7=$(build_one armv7-d16 arm-linux-gnueabihf-gcc arm-linux-musleabihf "$V7_FLAGS" "$G/repro7")
  R7C=$(build_one armv7-d16-compat arm-linux-gnueabihf-gcc arm-linux-musleabihf "$V7C_FLAGS" "$G/repro7c" "$P7C")
  [ "$R5" = "$H5" ] && [ "$R7" = "$H7" ] && [ "$R7C" = "$H7C" ] && echo "REPRODUCTIBLE : libc.a identiques sur deux constructions" \
    || { echo "ÉCHEC : constructions non reproductibles ($R5/$H5, $R7/$H7)" >&2; exit 1; }
fi
