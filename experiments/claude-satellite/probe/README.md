# sat-probe — sonde lecture seule (Claude, 20/12/2026)

    ./build.sh SYSROOTS OUT/     # construit, passe isa_gate, exécute sous QEMU, contrôle HWCAP

Sortie JSON : HWCAP, kuser helpers, présence des appels système, fb, evdev,
ALSA (contrôle seulement), DRM, attributs eMMC, réseau. Toute ouverture est en
O_RDONLY (sinon abort) ; aucun périphérique bloc ou de capture n'est ouvert.
Résultats QEMU ≠ tablette. Exécution sur appareil = lot à autoriser (copie de
fichier sous Android).
