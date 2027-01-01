# toolchain — sysroots musl statiques (Claude, 20/12/2026)

    apt-get source --download-only musl        # Ubuntu 24.04 : musl 1.2.4
    tar xJf musl_1.2.4-2.debian.tar.xz
    ./build-sysroots.sh --check-repro musl_1.2.4.orig.tar.gz musl_1.2.4.orig.tar.gz.asc \
        debian/upstream/signing-key.asc OUT/

Vérifie l'empreinte épinglée ET la signature OpenPGP amont, construit `OUT/armv5te`
et `OUT/armv7-d16` (+ `bin/musl-cc`), écrit `OUT/MANIFEST.txt`, et avec
`--check-repro` reconstruit et compare les `libc.a`. Dépendances :
gcc-arm-linux-gnueabi, gcc-arm-linux-gnueabihf, gnupg, make.

## Profil `armv7-d16-compat` (30/12/2026, Archos A70S)

Même ISA que `armv7-d16` (VFPv3-D16 hard-float, sans NEON), avec le correctif
`0001-eidolon-armv7-tp-runtime.patch` appliqué à musl 1.2.4. Le pointeur de thread
passe par `__a_gettp_ptr`, choisi au démarrage par `__set_thread_area`. Si le noyau
annonce HWCAP_TLS et que TPIDRURO relu après `set_tls` vaut bien l'adresse demandée,
c'est le registre (`mrc`). Sinon c'est le kuser `get_tls` (0xffff0fe0), vérifié lui
aussi (`a_crash` si faux). Les atomiques restent ldrex/strex/dmb en ligne.

Cause : sur l'A70S (2.6.29-omap1, HWCAP_TLS absent), le noyau n'entretient pas
TPIDRURO. musl ARMv7 d'origine lit 0 et plante au premier accès à `errno`
(pré-vol code 13 ; sonde 0.4 : PC dans `getauxval`, `errno = ENOENT`, adresse 0xffffffa4).

Les profils `armv5te` et `armv7-d16` sont inchangés (mêmes `libc.a`, mêmes binaires).
`test.sh SYSROOTS` vérifie les deux voies sous QEMU. La voie kuser y est exercée par
`banc_no_hwcap_tls.S`, une entrée de banc qui efface HWCAP_TLS de l'auxv (jamais livrée).
On y teste errno, `__thread` et deux fils. Construction reproductible (`--check-repro`).
