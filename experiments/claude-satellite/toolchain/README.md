# toolchain — sysroots musl statiques (Claude, 20/12/2026)

    apt-get source --download-only musl        # Ubuntu 24.04 : musl 1.2.4
    tar xJf musl_1.2.4-2.debian.tar.xz
    ./build-sysroots.sh --check-repro musl_1.2.4.orig.tar.gz musl_1.2.4.orig.tar.gz.asc \
        debian/upstream/signing-key.asc OUT/

Vérifie l'empreinte épinglée ET la signature OpenPGP amont, construit `OUT/armv5te`
et `OUT/armv7-d16` (+ `bin/musl-cc`), écrit `OUT/MANIFEST.txt`, et avec
`--check-repro` reconstruit et compare les `libc.a`. Dépendances :
gcc-arm-linux-gnueabi, gcc-arm-linux-gnueabihf, gnupg, make.
