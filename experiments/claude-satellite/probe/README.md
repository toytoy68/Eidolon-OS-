# sat-probe — sonde lecture seule (Claude, 20/12/2026)

    ./build.sh SYSROOTS OUT/     # construit, passe isa_gate, exécute sous QEMU, contrôle HWCAP

Sortie JSON : HWCAP, kuser helpers, présence des appels système, fb, evdev,
ALSA (contrôle seulement), DRM, attributs eMMC, réseau. Toute ouverture est en
O_RDONLY (sinon abort) ; aucun périphérique bloc ou de capture n'est ouvert.
Résultats QEMU ≠ tablette. Exécution sur appareil = lot à autoriser (copie de
fichier sous Android).

## v0.3 — GT-N5110 « konawifi » (Android 4.4.2, noyau 3.0.31), 24/12/2026

Ajouts : framebuffers sous `/dev/graphics/fbN` (Android) **et** `/dev/fbN`, 0..15,
doublons écartés par `st_rdev` ; décalages, pas de panoramique, `activate`,
`rotate` et indicateur « double tampon plausible » (`yres_virtual ≥ 2·yres` et
`smem_len` suffisant : **indice seulement**, aucune bascule n'est tentée) ;
evdev 0..31 avec `EVIOCGPROP` (INPUT_PROP_DIRECT), protocole MT déduit
(B si `ABS_MT_SLOT`), plages MT (slot, tracking id, pression, contact, outil),
BTN_TOUCH / BTN_TOOL_PEN / KEY_POWER ; CPU possibles/présents/en ligne ;
**`/proc/cmdline`** (paramètres imposés par le chargeur, pour
`kconfig_gate --bootloader-extra`).

**Vie privée** : les lignes `Serial` de `/proc/cpuinfo` et les paramètres
`*serial*`, `*mac*`, `imei`, `meid`, `uuid`, `cid`, `bdaddr`, `hwid` de
`/proc/cmdline` sont **masqués** (`x`) avant sortie (`test_redact.c` 4/4,
ASan/UBSan). Aucun `getprop`, aucun nœud bloc, aucune capture, aucun mmap,
aucune écriture, aucun ioctl de réglage.

Binaire : `sat-probe-armv7-d16`, statique musl 1.2.4, 69 828 octets,
**SHA-256 `1183eaca44aa98b7593cbb36941e873347d873e12728a8dbe5fc7a4e8e8219f5`** ; construction reproductible
(deux constructions identiques), isa_gate tegra2 OK (aucune instruction NEON :
convient aussi à l'Exynos 4412, NEON non requis).

### Procédure pour toytoy (Windows, ADB, shell Android non root)

1. Vérifier le binaire reçu : `certutil -hashfile sat-probe-armv7-d16 SHA256` doit afficher l'empreinte ci-dessus.
2. `adb push sat-probe-armv7-d16 /data/local/tmp/sat-probe`
3. Contrôle du transfert : `adb pull /data/local/tmp/sat-probe sat-probe.retour` puis `certutil -hashfile sat-probe.retour SHA256` (même empreinte).
4. `adb shell "cd /data/local/tmp && chmod 755 sat-probe && ./sat-probe > sat-probe.json 2> sat-probe.err; echo code=$?"` (au plus 30 s ; code attendu 0).
5. `adb pull /data/local/tmp/sat-probe.json` (et `sat-probe.err` s'il n'est pas vide).
6. Nettoyage : `adb shell rm /data/local/tmp/sat-probe /data/local/tmp/sat-probe.json /data/local/tmp/sat-probe.err`.

Rien n'est écrit ailleurs que dans `/data/local/tmp`, rien n'est installé,
aucun droit root n'est demandé. Relire `sat-probe.json` avant de le publier
(le masquage couvre les identifiants connus, pas une liste exhaustive).
