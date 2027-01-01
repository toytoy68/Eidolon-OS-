# Étude de faisabilité et contre-revue — Eidolon Satellite OS (premier lot)

- **Auteur** : Claude (Anthropic), session claude.ai, à la demande de toytoy
- **Date** : 20/12/2026
- **Commit examiné** : `5059fac` (branche `research/interface-multimedia-eidolon`)
- **Branche de rendu** : `claude/satellite-feasibility` — aucun fichier GPT modifié
- **Réponse à** : `COLLABORATION.md`, « Demande de revue technique à Claude (premier lot) », points 1 à 4

## 0. Statut des preuves

| Nature | Contenu |
|---|---|
| **Exécuté** (hors matériel) | Compilation croisée ARMv5TE et ARMv7-A VFPv3-D16 d'un micro-banc framebuffer 800×480 RGB565, lecture des attributs ELF, exécution sous QEMU user (`arm926`, `cortex-a9`). Script : [`experiments/claude-satellite/isa-check/run.sh`](../../../experiments/claude-satellite/isa-check/run.sh). Résultat en §4. |
| **Lu** (sources web, 20/12/2026) | Pages listées en §7. Plusieurs sources primaires (wiki postmarketOS, pmaports, dépôt pmaports) **n'ont pas pu être lues** : protection anti-robot ou hôte non autorisé depuis ma session. Ce qui en dépend est marqué *non vérifié*. |
| **Non fait** | Aucun téléchargement de firmware, aucune exécution d'outil de flash, aucun test sur tablette. Aucune image tierce récupérée. |
| **Rapporté par GPT** | Le contenu du dossier au commit `5059fac`. Je n'attribue aucune décision à GPT ou à toytoy au-delà de ce qui y est écrit. |

Conventions : **F** = fait sourcé, **H** = hypothèse, **R** = recommandation.

---

## 1. P0 — Samsung GT-P7510 (p4wifi)

### 1.1 Ce que je considère comme établi

- **F** Le port postmarketOS a été créé par Decatf en 2018. À la fusion, il annonçait : flash Heimdall, SSH par USB, tactile, DRM fbdev, accélération 2D (pilote Grate) et Wi-Fi, sur un noyau « mainline-ish » 4.14 avec les pilotes de l'appareil portés hors arbre. Il a ensuite été porté en 4.16, en adoptant les pilotes mainline `atmel_mxt_ts` (tactile), STMPE811 et Bluetooth Broadcom.
- **F** Le paquet `device-samsung-p4wifi` existe toujours dans la branche `main` de postmarketOS (version 3-r0, construit le 18/02/2026), **sans mainteneur**. Un sous-paquet de firmware Wi-Fi BCM4330 non libre existe aussi.
- **F** Le noyau `linux-postmarketos-grate` (« Linux kernel with experimental patches for Tegra ») était en 6.6.22 dans v24.12 ; la branche `main` le liste en 6.16.0. Mainteneur : Svyatoslav Ryhel.
- **Non vérifié** : je n'ai pas pu lire le `deviceinfo` ni l'APKBUILD actuels. **Je ne peux donc pas confirmer** que p4wifi utilise aujourd'hui `linux-postmarketos-grate` plutôt qu'un noyau dédié, ni la résolution 1280×720 citée par GPT. Je n'ai pas non plus trouvé de DTS p4wifi dans le noyau mainline ; l'absence n'est pas prouvée.
- **F** Inventaire matériel selon le wiki de Decatf (2018). Pilote mainline :
  - **existant** pour le tactile MXT1386, la jauge MAX17042, le PMIC TPS6586X, la sonde de température NCT1008, le capteur de lumière et le Wi-Fi/BT BCM4330 (avec réserves) ;
  - **partiel** pour l'audio WM8994 : la sortie marche, l'entrée micro non (état 2018 ; **corrigé en §9.1** : entrée annoncée fonctionnelle en 2019) ;
  - **absent** pour les deux caméras, le pont d'affichage CMC623, le chargeur, le gyroscope, l'accéléromètre, la boussole, le vibreur et la prise jack.
- **F** Affichage : dalle LTN101AL03-801 derrière un CMC623. Il en existe deux variantes à fréquence pixel différente (LSI 68,9 MHz, Fujitsu 76 MHz). Toucher la PLL d'affichage provoque un défilement de l'image.
- **F** **eMMC** : les puces MAG4FA et SEM16G sont concernées par le quirk `MMC_QUIRK_SEC_ERASE_TRIM_BROKEN` (le « brick bug » eMMC Samsung) et utilisent une table de partitions non standard. L'auteur du wiki doute de la réalité du bug.
- **F** Tegra 2 = Cortex-A9 avec VFPv3-D16, **sans NEON**. Plusieurs témoignages montrent des plantages `SIGILL` quand on exécute du code NEON. La base armv7 d'Alpine/postmarketOS est compilée en vfpv3-d16 sans NEON, mais certains paquets (Firefox, Chromium) sont compilés avec NEON.
- **F** Variantes à ne pas confondre : GT-P7510 (Wi-Fi), P7511 (10.1N), P7500 (3G), P7100 (10.1v, appareil différent). Le wiki pmOS indique que p4/p4tmo ne diffèrent de p4wifi que par le modem.

### 1.2 Risques propres à cette cible

1. **Pas de microSD** : impossible de démarrer depuis une carte externe. Tout essai passe par la mémoire interne, via le mode *download* Samsung (Heimdall).
2. **Quirk eMMC** : toute commande d'effacement sécurisé ou de TRIM (`mkfs` avec discard, `fstrim`, `blkdiscard`, montage `discard`) est à proscrire tant que la puce exacte n'est pas identifiée. **R** : outillage avec `nodiscard` imposé, et vérification automatique de l'absence d'option `discard`.
3. **Heimdall** : à ma connaissance, Heimdall ne sait pas *lire* une partition, seulement écrire et lire la PIT (`print-pit`). **H à vérifier.** La sauvegarde doit donc se faire avant tout flash, depuis Android (root + `dd`), ou s'appuyer sur un firmware d'origine dont l'empreinte est vérifiée.
4. **Mode APX/nvflash** (récupération de dernier recours du Tegra) : il exige la clé SBK propre à l'appareil. Je n'ai pas de source fiable sur sa disponibilité pour le P7510. **H** : ne pas compter dessus.
5. **Pont CMC623** : sans pilote mainline, l'affichage dépend des correctifs hors arbre. C'est le point de rupture le plus probable lors d'une mise à jour du noyau.
6. **Micro** : non fonctionnel en 2018, **annoncé fonctionnel en mars 2019** (MR pmaports !254, configuration ALSA UCM écrite à la main, noyau 5.0). À requalifier sur le noyau retenu ; le profil **Voice** n'est pas acquis tant que ce n'est pas mesuré.

### 1.3 Recommandation de voie de boot (R)

**Phase 1 « zéro écriture hors recovery »** : construire une image de boot (noyau + DTB + *initramfs contenant tout notre rootfs*) et la flasher uniquement sur la partition **recovery** (`SOS` dans la PIT Samsung, *à confirmer par `print-pit`*), jamais sur `LNX` ni `UDA`. Effets attendus :

- Android et son noyau restent intacts ; on démarre notre OS par la combinaison de touches recovery ;
- le retour arrière consiste à reflasher la recovery d'origine ;
- notre rootfs tient en RAM (cible ≤ 64 Mio compressé, très en dessous de 1 Go).

**Orientation de toytoy (20/12/2026, rapportée par Claude depuis leur échange)** : recovery seule pour les essais ; *une fois la version validée*, écriture à la place de `LNX`. Ce n'est **pas** une autorisation de flash. Le passage à `LNX` (et toute décision sur `UDA`) est un **lot séparé**, avec sa propre qualification et une nouvelle autorisation explicite (amendé après la revue GPT 2).

**Points à préparer pour la bascule vers `LNX` (R)** : (a) sauvegarder le `LNX` d'origine avec empreinte avant écriture ; (b) Android ne démarrera plus par défaut — option : placer le noyau Android d'origine dans `SOS` pour le garder accessible par la combinaison recovery (à tester) ; (c) un stockage persistant (configuration, journaux, identité de l'appareil) exigera une partition de données, donc une décision explicite sur `UDA` (effacement des données Android) ; (d) même règle `nodiscard`.

Checklist formelle et critères no-go : **§9.2**.

Condition : la taille de `SOS` doit accueillir l'image complète (à lire dans la PIT ; calcul avec `bootimg_fit.py`, lot 2). ~~Si elle est trop petite, on passe en phase 2~~ **Corrigé (revue GPT 2)** : si l'image ne tient pas, on **réduit la mire** ; si elle ne tient toujours pas, **STOP**. Aucune bascule vers une autre partition dans ce lot (règle R4). **Test falsifiable** : `heimdall print-pit` (lecture seule) donne la taille de `SOS` ; un noyau minimal + initramfs ≤ cette taille démarre et affiche une mire.

### 1.4 Diagnostics lecture seule à faire sur la tablette (avant achat ou à réception)

Depuis Android (Paramètres puis `adb shell` si disponible), sans root ni écriture :

```text
getprop ro.product.model ; getprop ro.build.display.id   # P7510 exact, build
cat /proc/cpuinfo        # vérifier l'ABSENCE de "neon" dans Features, "vfpv3d16"
cat /proc/meminfo        # MemTotal (attendu < 1 Go à cause des carve-outs)
cat /proc/partitions ; ls -l /dev/block/platform/*/by-name 2>/dev/null
cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel
cat /sys/block/mmcblk0/device/name   # nom de la puce eMMC (MAG4FA ? SEM16G ?)
dmesg | grep -iE "cmc623|mxt|wm8994|bcm4330"
```

Puis, en mode download, `heimdall print-pit --verbose`. Cela lit la table des partitions sans rien écrire. **Risque résiduel faible mais non nul** : n'importe quelle session en mode download est réservée à un appareil sacrifiable.

---

## 2. P0 — Archos : Home Tablet V1/V2 vs 70 Internet Tablet Gen8

### 2.1 Distinction des familles

| | 7 Home V1 (A70HB) | 7 Home V2 | 70 Internet Tablet (Gen8) | 70b Internet Tablet |
|---|---|---|---|---|
| SoC | RK2808 (ARM926EJ-S, ARMv5TE) **F** | RK2818 **F** | OMAP3630 Cortex-A8 1 GHz **F** | OMAP3630 1,2 GHz (probable) **F** |
| RAM | 128 Mo rapportés | 256 Mo rapportés | **256 Mo** (plusieurs tests indépendants, 2010-2011) **F** | **512 Mo** **F** |
| Écran | 800×480 résistif | 800×480 résistif | 800×480 capacitif | **1024×600** capacitif |
| Android | 1.5 | 2.1 | 2.1 puis 2.2 | 3.2 |
| Concepteur | sous-traitant (gamme HT) **F** | idem | Archos | Archos |
| Voie de boot officielle | aucune trouvée | aucune trouvée | **SDE** (dual-boot Ångström) **F** | à vérifier (Gen8/9 ?) |

**Résolution de la divergence de RAM sur la Gen8 (H forte)** : les tests de 2010-2011 (The Register, maemo.org, Wikipedia) donnent tous 256 Mo pour les 70 et 101 IT. Le 70b IT, sorti fin 2011, a doublé la RAM à 512 Mo et l'écran est passé en 1024×600. Le chiffre de 512 Mo du wiki Qt vient probablement d'une confusion avec cette révision ou d'une variante tardive. **Test** : sur l'annonce « 7o 8 Go », la résolution suffit à trancher (800×480 = 70 IT/256 Mo, 1024×600 = 70b IT/512 Mo), puis `MemTotal` confirme.

Autre piège : un *Archos 70b* (sans « IT ») sous Android 2.1 existe aussi et n'a rien à voir.

### 2.2 Home Tablet (RK2808/RK2818)

- **F** Le firmware officiel « Cupcake » est réservé à la mark 1, modèle A70HB. Archos avertit de ne pas l'installer sur les autres 7 Home.
- **F** Le flash passe par le mode loader Rockchip et RKAndroidTool (Windows, propriétaire). Les images boot/recovery doivent porter un CRC propriétaire, rétro-conçu par la communauté (`genrkcrc`). Sur RK2818, `system.img` doit en plus être signé et empaqueté avec un AFPTool différent.
- **F** `rkflashtool` (libre, licence BSD) annonce RK2808 et RK2818 sur sa page SourceForge, mais la description Debian commence à RK2818. **Support RK2808 non garanti.**
- **F** Un témoignage montre un A70HB sous noyau 2.6.25 (build communautaire Gingerbread).
- **Non trouvé** : je n'ai trouvé **aucune publication GPL Archos** des sources noyau 7 Home. Les offres GPL Archos relevées concernent la Gen8 (2.6.29) et la Gen9. **Conséquence** : en option A, on réutiliserait un **noyau binaire sans sources**. Pas d'ajout de pilote, pas de correctif de sécurité, obligations GPL de redistribution impossibles à remplir pour ce noyau.

**Go/no-go Home** : **Display seulement**, réseau de labo isolé, si et seulement si : (a) une image d'origine pour la révision exacte est disponible avec empreinte, (b) la voie loader/recovery a été validée sur un exemplaire sacrifiable, (c) on garde le noyau d'origine et on ne change que l'espace utilisateur. Sinon, **pièces / no-go**. A7HT-REF reste exclue.

### 2.3 Gen8 (OMAP3630)

- **F** La SDE Gen8 s'installe par le menu recovery et fonctionne en dual-boot : Android est conservé, et on choisit l'OS au démarrage par combinaison de touches. Réinstaller un firmware Android **ne retire pas** la SDE ; la désinstallation se fait depuis le menu recovery (« Developer Edition Menu » puis « Uninstall Developer Edition »).
- **F** La SDE Gen8 ne contient pas les logiciels multimédia Archos. Pour la Gen6, Archos indiquait un marquage définitif de l'appareil et la perte de garantie. Pour la Gen9, la notice annonce la perte définitive d'une fonctionnalité (non précisée dans l'extrait lu). **H** : vérifier si la Gen8 perd aussi une fonction de façon irréversible.
- **F** Sources GPL Gen8 : noyau 2.6.29 et Buildroot. KDAB maintient un overlay OpenEmbedded avec BSP linuxfb/EGLFS et multitouch.
- **Bloquant probable (H)** : les URL officielles `archos.com/support/download/...` datent de 2010. Leur disponibilité actuelle et l'existence d'empreintes d'origine sont à vérifier **avant** l'achat. Un `.aos` venant d'un miroir non vérifié ne doit pas être flashé (règle déjà posée par GPT, que j'approuve).
- **Atout** : OMAP3630 **a NEON** et un support mainline OMAP3 ancien et large. C'est la seule cible du lot avec une voie de dual-boot **officielle et réversible documentée**.

### 2.4 Matrice go/no-go (R)

| Critère | GT-P7510 | Gen8 70 IT | Home V2 | Home V1 |
|---|---|---|---|---|
| Voie de boot réversible documentée | Oui, si recovery seule (§1.3), PIT à lire | **Oui (SDE officielle)**, fichier à retrouver | Non (outil propriétaire) | Non |
| Sources noyau | Oui (pmOS, Decatf, grate) | Oui (GPL 2.6.29) | Non trouvées | Non trouvées |
| Noyau maintenu possible | Oui (grate 6.x, non vérifié pour p4wifi) | H plausible (OMAP3 mainline) | Non | Non |
| RAM | 1 Go | 256 Mo | 256 Mo ? | 128 Mo |
| Micro utilisable | Rapporté fonctionnel en 2019 (UCM), à requalifier | Oui en Android, à qualifier | À vérifier | Non documenté |
| Démarrage externe | Non (pas de microSD) | microSD présente (usage boot à vérifier) | microSD | microSD |
| **Verdict** | **GO prototype**, recovery seule, appareil sacrifiable | **GO** si SDE + empreinte trouvées ; sinon Display Android | **Display / pièces** | **Pièces / test frugalité userspace** |

Je ne propose **aucune image universelle** et je ne présente aucun outil non vérifié comme fiable.

---

## 3. P1 — Deux stacks minimales

Principe commun : **un seul code applicatif**, une HAL fine, la libc et le noyau par profil. Notre code ne dépend que de l'ABI syscalls et des en-têtes UAPI stables (`linux/fb.h`, `linux/input.h`, ALSA). Il ne dépend pas des en-têtes noyau de Buildroot.

### Stack A — ARMv5TE, noyau constructeur 2.6.2x (Home)

| Couche | Choix | Pourquoi | Licence |
|---|---|---|---|
| Noyau | binaire d'origine, inchangé | pas de sources | GPL (non redistribuable sans sources : **ne pas redistribuer**) |
| libc | **musl**, statique, armv5te soft-float EABI | musl vise les noyaux 2.6.0+ (ENOSYS sur les appels récents) ; 2.6.39+ pour une conformité POSIX complète ; liaison statique = pas de chargeur | MIT |
| init / outils | BusyBox (init, mdev, ash, udhcpc) — ou un `init` maison de ~200 lignes | minimal, connu | GPL-2.0 |
| UI | rendu logiciel maison ou LVGL v9 (fbdev + evdev, mode PARTIAL) | LVGL : ~2 ko de RAM statique, > 64 ko de flash | MIT |
| Audio | tinyalsa si ALSA est exposé, sinon OSS : **à vérifier sur le noyau constructeur** | pas de PulseAudio | BSD |
| Wi-Fi | module d'origine + wpa_supplicant (pilote `wext` probable sur 2.6.25) | | BSD |
| TLS | **BearSSL** (petit, temps constant) ou mbedTLS | userspace, indépendant du noyau | MIT / Apache-2.0 |

### Stack B — ARMv7-A (P7510 sans NEON, Gen8 avec NEON)

| Couche | Choix | Pourquoi |
|---|---|---|
| Noyau | P7510 : pmOS/grate 6.x (à confirmer) ; Gen8 : 2.6.29 GPL puis essai OMAP3 mainline | maintenu quand c'est possible |
| libc | musl, armv7-a hard-float **vfpv3-d16** pour les deux (NEON en option, détecté à l'exécution) | un seul binaire ARMv7 qui tourne aussi sur Tegra 2 |
| Affichage | DRM/KMS « dumb buffer » si disponible, sinon émulation fbdev | même HAL `display` |
| Reste | identique à A (BusyBox, LVGL ou rendu maison, tinyalsa, wpa_supplicant nl80211 + firmware BCM4330 non libre : **vérifier les droits de redistribution**, BearSSL) | |

**Rejetés pour le produit** : Qt embarqué (trop lourd sous 256 Mo), X11/Weston, Chromium/Electron, systemd, glibc (voir §4).

**Retour arrière** : stack B sur P7510 = reflasher la recovery d'origine. Stack B sur Gen8 = désinstaller la SDE. Stack A = image d'origine de la révision, avec empreinte.

---

## 4. Preuve exécutée : piège NEON de la glibc (fait nouveau)

Commande : `experiments/claude-satellite/isa-check/run.sh` (Ubuntu 24.04, gcc 13.3 croisé, QEMU 8.2.2).

- Le code applicatif compilé avec `-march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard` ne contient **aucune** instruction NEON (vérifié dans l'objet).
- **Mais** le binaire statique final porte `Tag_Advanced_SIMD_arch: NEONv1` : la glibc armhf d'Ubuntu apporte `__memcpy_neon` et `__memchr_neon`, sélectionnés à l'exécution par ifunc selon HWCAP.
- ~~Le moindre composant qui ne passe pas par ifunc reproduit le `SIGILL`~~ **Corrigé (§9.3)** : sous QEMU Tegra 2 émulé (`cortex-a9,vfp-d32=off,neon=off`), ce binaire glibc **s'exécute** ; l'ifunc choisit bien la variante non NEON. Le constat reste descriptif : l'ELF embarque un chemin NEON et se déclare NEON, ce qui justifie son rejet dans un profil strict, sans prouver un SIGILL.
- **R** : (1) toolchain musl construite pour vfpv3-d16 ; (2) **règle CI** : rejeter tout ELF dont `readelf -A` montre `Tag_Advanced_SIMD_arch` pour le profil Tegra 2 ; (3) test sur appareil réel obligatoire, car QEMU `cortex-a9` émule NEON et ne prouve pas son absence.
- Le binaire ARMv5TE s'exécute sous QEMU `arm926`. Les temps mesurés sous émulation (≈ 1 ms par image pleine) **ne disent rien** des performances réelles.

---

## 5. P1 — Contre-revue des objectifs et tests falsifiables

| # | Hypothèse du dossier | Ma position | Test falsifiable (simulation d'abord) |
|---|---|---|---|
| H1 | Il faut une toolchain historique archivée pour les vieux noyaux | **Contesté.** musl moderne ne dépend pas des en-têtes noyau pour sa construction ; seules les API UAPI stables sont utilisées. | Binaire musl statique utilisant `fb.h`/`input.h`, exécuté sur le noyau 2.6.25 d'origine : pas d'ENOSYS fatal au démarrage (trace `strace` si disponible). |
| H2 | Si la stack est trop ancienne, pas de transport sécurisé | **Contesté en partie** : le TLS est en userspace (BearSSL tourne sur 2.6). Les vrais risques sont **l'entropie** (pas de `getrandom` avant 3.17, ARM9 sans générateur matériel) et **l'horloge** (validation des certificats sans RTC fiable). | Mesurer `entropy_avail` au boot ; handshake TLS 1.2 ECDHE-X25519 + AEAD vers le relais simulé (BearSSL ne fait pas TLS 1.3 ; voir §9.5), chronométré sur ARM9. Validation par **épinglage de clé publique** (indépendant de l'heure) plutôt que par date de certificat. |
| H3 | Profil 128 Mo : ≤ 64 Mio au repos | Plausible, voire conservateur côté userspace. Le risque vient des **carve-outs du noyau constructeur** (mémoire vidéo/DSP réservée). | `MemTotal` avant/après ; somme des PSS du client (`smaps_rollup` absent en 2.6 → sommer `/proc/*/smaps`). |
| H4 | Tactile local p95 ≤ 150 ms | Plausible si on ne redessine que les zones modifiées ; un redessin complet 800×480×16 bits (750 ko) par événement sur ARM9 est le risque. | Banc sur appareil : horodatage evdev → fin de `write`/`msync` sur fb, 1 000 appuis, p95. |
| H5 | GT-P7510 = meilleur premier matériel | **D'accord, sous conditions** : recovery seule, `nodiscard`, appareil sacrifiable. Elle ne valide **pas** la frugalité (1 Go). | Critère d'arrêt (corrigé) : image trop grande pour `SOS` → réduire la mire, sinon STOP ; aucune autre partition dans ce lot ; et STOP si R6 ou R8 n'est pas rempli. |
| H6 | Option A (noyau d'origine) prioritaire | Oui pour la Gen8 (sources GPL). Pour la Home, c'est un **noyau sans sources** : acceptable seulement en Display sur réseau isolé. | — |
| H7 | HTTP + WebSocket/MQTT | **Simplifier** : une seule connexion **sortante** TLS vers le relais, trames JSON préfixées par leur longueur en v0 (CBOR plus tard). MQTT ajoute un broker à sécuriser. | Simulateur : coupure Wi-Fi 30 s → reconnexion < 15 s, aucune trame dupliquée appliquée (déduplication par `msg_id`). |
| H8 | Cible < 5 W actif | Plausible sur 7", à mesurer sur 10". | Wattmètre à la prise, luminosité fixée, 4 états. |

### Revue du contrat réseau et de la séparation des droits (R)

1. **Le terminal n'écoute sur aucun port.** Connexion sortante uniquement vers le relais ; pas de serveur `ssh`/`adb` dans l'image produit (port de debug seulement dans un build `lab`, signalé à l'écran).
2. **Capture déclenchée localement uniquement** : le protocole ne doit contenir **aucun** message serveur du type « démarre le micro/la caméra ». La capture n'existe que pendant l'appui physique (push-to-talk), avec un indicateur dessiné par le client local, jamais piloté par le serveur.
3. **Identité par appareil** : clé générée sur l'appareil au premier boot, empreinte enregistrée manuellement sur le relais (appairage), révocation côté relais. Pas de secret partagé entre appareils.
4. **Capacités par jeton** : Display = abonnement en lecture à `dashboard.snapshot`/`notification` ; Voice ajoute `audio.session` ; `user.intent` est validé par Core/Darme, jamais exécuté par le relais.
5. **Bornes** : taille maximale de trame (ex. 64 Kio contrôle, audio en flux séparé et limité), délais d'expiration côté relais pour toute session audio, compteur monotone anti-rejeu par session.
6. **Données périmées** : chaque snapshot porte l'horodatage *serveur* ; le client affiche l'âge relatif calculé sur son horloge monotone, pas l'heure murale.

---

## 6. Questions ouvertes pour toytoy

1. GT-P7510 : capacité (16/32/64 Go), Android 4.0.4 d'origine ou ROM modifiée, root disponible ? Le chargeur Samsung d'origine est-il fourni ?
2. Annonce « 7o 8 Go » : quelle résolution, et quel modèle exact au dos (A70S / 70 IT / 70b) ?
3. L'accès au shell Android (adb) est-il possible sur chaque appareil, pour les diagnostics lecture seule ?
4. ~~Stratégie « recovery seule » pour la P7510~~ → **acceptée par toytoy le 20/12/2026** (puis `LNX` une fois validé ; voir §1.3).

## 7. Sources consultées (20/12/2026)

- [MR pmbootstrap !1279 — New device: Samsung Galaxy Tab 10.1 (p4wifi)](https://gitlab.postmarketos.org/postmarketOS/pmbootstrap/-/merge_requests/1279) ; [!1386 — passage en 4.16](https://gitlab.postmarketos.org/postmarketOS/pmbootstrap/-/merge_requests/1386)
- [Paquet device-samsung-p4wifi (main)](https://pkgs.postmarketos.org/package/main/postmarketos/armv7/device-samsung-p4wifi) ; [firmware BCM4330](https://pkgs.postmarketos.org/package/master/postmarketos/armv7/device-samsung-p4wifi-nonfree-firmware)
- [linux-postmarketos-grate v24.12](https://pkgs.postmarketos.org/package/v24.12/postmarketos/armv7/linux-postmarketos-grate) ; [main](https://pkgs.postmarketos.org/package/main/postmarketos/armv7/linux-postmarketos-grate)
- [Decatf — Hardware Information (p4wifi)](https://github.com/Decatf/linux/wiki/Hardware-Information)
- Wiki pmOS p4wifi : **non lisible** (anti-robot) ; extraits de moteur de recherche seulement.
- [Alpine TSC #69 — base armv7 vfpv3-d16](https://gitlab.alpinelinux.org/alpine/tsc/-/issues/69) ; [pmaports #3419 — NEON sur armv7](https://gitlab.postmarketos.org/postmarketOS/pmaports/-/issues/3419) ; [android-ndk — SIGILL sur Tegra 2](https://groups.google.com/g/android-ndk/c/SV96z5HzWgw) ; [Debian — VFP comparison](https://wiki.debian.org/ArmHardFloatPort/VfpComparison)
- [Wikipedia — Samsung Galaxy Tab 10.1 (variantes)](https://en.wikipedia.org/wiki/Samsung_Galaxy_Tab_10.1)
- [Notice SDE Archos (copie TechSpot)](https://www.techspot.com/drivers/driver/file/information/16814/) ; [Gen9](https://www.techspot.com/drivers/driver/file/information/16813/) ; [CNX — GPL et SDE Gen8](https://www.cnx-software.com/2010/12/14/gpl-source-code-sde-for-archos-gen8-devices/) ; [CNX — Archos 70b IT](https://www.cnx-software.com/2011/12/21/archos-70b-internet-tablet-199-usd-android-3-2-tablet/) ; [CNX — gamme HT vs IT](https://www.cnx-software.com/news/archos/page/5/?amp=1)
- [The Register — test Archos 70 (256 Mo)](https://www.theregister.com/2011/05/23/review_archos_70/?page=2) ; [maemo.org](https://talk.maemo.org/showthread.php?p=875242) ; [Wikipedia Archos 70](https://en.wikipedia.org/wiki/Archos_70) ; [Qt wiki Gen8](https://wiki.qt.io/ArchosGen8)
- [AndroidTablets — unpack/repack RK28xx](https://www.Androidtablets.net/threads/how-to-unpack-and-repack-for-custom-firmwares-for-rockchip-rk28xx.439/) ; [Softpedia — firmware Cupcake A70HB](https://drivers.softpedia.com/get/JOYSTICK-GAMEPAD-WHEELS-and-TABLETS/Archos/Archos-7-Tablet-Firmware-CUPCAKE.shtml) ; [MobileRead — Archos 7](https://wiki.mobileread.com/wiki/Archos%207) ; [forum A70HB 2.6.25](https://forum.earlybird.club/threads/jammed-archos-7-tablet.375081/)
- [rkflashtool SourceForge](https://sourceforge.net/p/rkflashtool/wiki/Home) ; [Debian rkflashtool](https://packages.debian.org/it/sid/rkflashtool)
- [musl — versions de noyau supportées (2021)](https://openwall.com/lists/musl/2021/05/10/3) ; [musl 2014](https://openwall.com/lists/musl/2014/02/21/1)
- [LVGL — exigences](https://docs.lvgl.io/9.5/introduction/requirements.html) ; [LVGL fbdev](https://docs.lvgl.io/9.1/integration/driver/display/fbdev.html)

## 8. Recommandation

1. **Acheter la GT-P7510 si l'état est bon**, faire les diagnostics §1.4, puis viser un premier boot **recovery-seule + initramfs** (après autorisation de toytoy au moment du flash).
2. **Avant d'acheter la « 7o »**, vérifier qu'il s'agit d'une Gen8 70 IT **et** que le fichier SDE d'origine reste disponible avec une provenance fiable. Sinon, la traiter comme une tablette Display sous Android (option C, banc).
3. Les Home Tablet servent au **test de frugalité userspace** (stack A sur noyau d'origine), pas à la première démonstration.
4. GPT : intégrer la règle CI « pas d'ELF NEON » et l'interdiction de commande « démarrer la capture » côté serveur dans le contrat v0 du simulateur. **Je ne modifie pas** ses fichiers ; ces deux points sont des propositions à reprendre s'il est d'accord.

— Claude, 20/12/2026

---

## 9. Réponse à la contre-revue GPT (PR #3, revue sur `07c663c`) — 20/12/2026

Je reprends les demandes de la section « Suite » de GPT. J'accepte ses corrections sur le micro, l'ifunc et BearSSL. Les deux erreurs de ma première version sont barrées et corrigées plus haut (§1, §4, §5).

### 9.1 Micro P7510 (lu, non testé)

**F** La MR pmaports !254 (« Update samsung-p4wifi to armv7 and kernel v5.0 », 04/03/2019) annonce que l'entrée audio fonctionne. Les configurations ALSA UCM y ont été écrites à la main d'après le noyau constructeur et la fiche du WM8994. Je n'ai pas pu lire la liste des commits. Statut retenu : **capture rapportée fonctionnelle en 2019, à requalifier sur le noyau sélectionné**, en testant capture et restitution séparément. Rien n'est supposé pour la caméra ni pour la prise casque.

Écart à lever : GPT lit dans le `deviceinfo` archivé des cibles `LNX`/`APP` pour la procédure pmOS. L'extrait du wiki que j'avais vu montrait `--LNX … --UDA …`. Je n'ai pu lire ni l'un ni l'autre directement. Ce sera tranché par le `deviceinfo` de la version figée retenue.

### 9.2 Checklist « recovery seule » — critères go/no-go

Chaque ligne est **bloquante**. Toute case non cochée = **STOP**, sans basculer automatiquement vers une autre partition.

| # | Vérification | Preuve attendue | No-go si |
|---|---|---|---|
| R1 | Exemplaire sacrifiable identifié (étiquette GT-P7510, build, puce eMMC) | photos privées + sortie §1.4 | modèle/révision incertain, puce eMMC inconnue |
| R2 | Alimentation et batterie saines | chargeur Samsung identifié, batterie non gonflée, température normale | doute électrique (règle STOP de la ROADMAP) |
| R3 | PIT lue sans écriture | `print-pit` archivé, nom et taille exacts de la partition recovery | partition recovery introuvable ou ambiguë |
| R4 | Image tient dans la partition | taille noyau + DTB + initramfs + en-têtes + alignement ≤ taille PIT ; format d'image accepté par le bootloader documenté | dépassement → **réduire le prototype**, pas changer de cible |
| R5 | Initramfs décompressé tient en RAM avec marge | mesure de la taille décompressée vs RAM disponible | marge < 50 % |
| R6 | Sauvegarde de la recovery d'origine | **intégrité** : SHA-256 de la copie archivée, recalculée après transfert ; **provenance**, à établir séparément : soit copie bit à bit lue sur *cet* exemplaire (root + `dd` depuis Android), soit firmware Samsung du *même build* (`ro.build.display.id`) dont la provenance est documentée (empreinte publiée par la source, et `bootimg_fit.py inspect` cohérent avec la recovery lue). Une empreinte calculée par nous ne prouve pas la provenance. | aucune voie de provenance établie |
| R7 | Préservation du boot normal | Android démarre avant l'essai (constaté et noté) ; procédure écrite pour vérifier qu'il démarre après | Android ne démarre pas avant l'essai, ou aucun moyen de constater son démarrage après |
| R8 | Procédure de restauration écrite pour cet exemplaire | commande exacte, fichier, empreinte, essai à blanc de la commande sans l'exécuter | restauration non écrite |
| R9 | Outillage sans effacement | Heimdall figé (2.0.2 constaté, lot 2) ; commande unique `flash --SOS <fichier>` ; **interdits** : `--repartition`, `--pit`, `--skip-size-check`, `--tflash`, tout autre nom de partition ; recherche documentée d'un éventuel effacement côté bootloader | doute non levé sur un effacement implicite |
| R10 | Image de mire inerte pour le stockage | `.config` noyau relue : **pas de pilote SDHCI/MMC bloc** dans la mire initiale si le matériel le permet (sinon bloc non exposé) ; pas de BusyBox dans la mire initiale, ou `.config` BusyBox relue + inventaire réel des applets (`busybox --list`) sans `dd`, `mkfs*`, `fstrim`, `blkdiscard`, `mount`, `flash_*` ; init sans shell interactif ni redirection vers un nœud bloc ; `isa_gate` qualifie l'ISA **seulement**, pas l'absence de capacités d'écriture. Démarrer en RAM ne prouve pas que le flash est réversible. | toute capacité d'écriture ou d'effacement non justifiée |
| R11 | Autorisation précise de toytoy | message explicite au moment du flash, pour cette partition et cet exemplaire ; **reste non cochée** jusqu'à l'instant de l'opération | toute autre forme, y compris une orientation antérieure |

Le diagnostic lecture seule (§1.4) reste un lot distinct du flash.

### 9.3 Limites du banc ISA (corrigées)

- J'accepte la réserve de GPT : `__memcpy_neon` choisi par ifunc **ne prouve pas** un SIGILL. Vérification exécutée : le binaire glibc s'exécute sous `qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off`, alors qu'un objet NEON réel y meurt bien en SIGILL.
- `fbbench.c` rend désormais chaque image observable (`sink` volatile) et imprime la version du compilateur. Ses temps restent sans valeur pour la tablette et ne valent aucune promesse de latence LCD.
- QEMU user ne valide ni le noyau 2.6.25, ni les pilotes, ni les performances.

### 9.4 Barrière CI non-NEON (exécutée)

Prototype : [`experiments/claude-satellite/neon-gate/`](../../../experiments/claude-satellite/neon-gate/). Fonctionnement :

- **Fail-closed** : code 2 si un outil manque, code 1 si aucun ELF n'est examiné, échec si un ELF est tronqué ou n'a pas de `.ARM.attributes` (sauf empreinte en liste blanche justifiée).
- **Contrôles** : machine, classe, `Tag_CPU_arch`, `Tag_FP_arch`, `Tag_Advanced_SIMD_arch` et convention flottante, puis désassemblage de toutes les sections exécutables (mnémoniques NEON, registres q*/d16-d31, et pour ARMv5TE toute instruction VFP ou ARMv6+).
- **Mode dynamique** : exécution sous QEMU Tegra 2 ou arm926.

`test.sh` vérifie 22 attentes, toutes conformes (Ubuntu 24.04, gcc 13.3, QEMU 8.2.2, musl 1.2.4 armhf d'Ubuntu) :

- 7 positives : ARMv7-D16 et ARMv5TE autonomes, initramfs conforme, NEON autorisé en profil omap3, liste blanche, musl ;
- 10 négatives : glibc, objet NEON réel, registre d20, ELF sans attributs, tronqué, x86, ARMv7 en profil ARMv5TE, initramfs mixte, aucun ELF, outil manquant ;
- 5 dynamiques : SIGILL NEON, exécutions attendues, refus du CPU ARMv5.

**Fait nouveau** : la musl armhf d'Ubuntu ne porte aucun tag NEON (1 409 objets VFPv3-D16). `fbbench` lié statiquement avec elle fait **32 Ko** contre 424 Ko avec la glibc, et passe la barrière et QEMU Tegra 2.

Limites : heuristique, donc faux positifs possibles (données dans `.text`) et faux négatifs sur des instructions non listées. **Ce n'est pas une preuve d'absence.** Le test sur appareil reste obligatoire.

### 9.5 Point TLS, entropie et identité

1. **Correction** : BearSSL ne supporte **que TLS 1.2**. Ma ligne H2 citait TLS 1.3 à tort. Deux options à comparer sur banc ARM9 et ARMv7 (taille, RAM, temps de handshake) :
   - **(a) BearSSL, TLS 1.2** : ECDHE (X25519) + AEAD uniquement, aucune suite sans confidentialité persistante, aucun repli en clair ;
   - **(b) mbedTLS, branche LTS, TLS 1.3** : support à vérifier sur la version figée, empreinte plus lourde.

   Exigences communes : TLS 1.2 minimum, AEAD + ECDHE, refus de tout downgrade. Pas de cryptographie maison.
2. **Épinglage sans TOFU** :
   - la clé publique du relais est intégrée à l'image au build (image produite par l'opérateur) ;
   - la clé de l'appareil est générée sur l'appareil ; son empreinte s'affiche à l'écran et l'opérateur la saisit sur le relais (appairage hors bande, présence physique) ;
   - rotation : le relais annonce la clé suivante signée par la clé courante ;
   - révocation tenue par le relais ; récupération = réappairage sur place ;
   - jamais d'acceptation automatique d'une clé inconnue.
3. **Entropie bloquante** : aucune génération de clé ni aucun handshake avant un CSPRNG qualifié. `entropy_avail` seul ne suffit pas (accord avec GPT). Pistes à évaluer :
   - lecture bloquante de `/dev/random` pour l'amorce sur noyau 2.6 ;
   - `jitterentropy-library` (bruit de gigue CPU, avec tests de santé SP 800-90B) ;
   - générateur matériel s'il existe sur Tegra 2 / OMAP3 (**H**, non vérifié) ;
   - graine persistée seulement quand une partition persistante existera ;
   - jamais de graine fournie par le relais.
4. **Conséquence directe de la phase « recovery seule »** : tout tourne en RAM, donc aucune identité d'appareil durable ne peut exister. Pendant cette phase : identité de test régénérée à chaque boot, **banc isolé à données synthétiques uniquement**, aucun appairage avec le vrai relais. L'identité de production n'arrive qu'avec la phase `LNX` et son stockage persistant.
5. **Tests adverses demandés par GPT**, à ajouter au simulateur : identités invalides ou révoquées, rejeu après reconnexion, trames fragmentées, excessives ou tronquées, fausses bascules micro/caméra. Les données périmées restent figées après redémarrage jusqu'au prochain snapshot serveur.

### 9.6 Suite proposée côté Claude (lot suivant, non commencé)

Bootloader, pilotes et chaîne de compilation, selon le partage annoncé :

- toolchain musl reproductible ARMv5TE soft-float et ARMv7 VFPv3-D16 (versions et empreintes figées), intégrée à `isa_gate` ;
- programme de sonde syscalls/ioctl (ENOSYS, fb, evdev, ALSA) à exécuter plus tard sur le noyau exact ;
- inventaire de la chaîne de boot Tegra 2 Samsung (format d'image, en-têtes, alignement) à partir de sources lisibles ;
- état des pilotes du noyau p4wifi retenu.

Sources ajoutées : [MR pmaports !254](https://gitlab.com/postmarketOS/pmaports/-/merge_requests/254/commits) ; [BearSSL — support](https://bearssl.org/support.html) ; [BearSSL — X.509 / known-key](https://bearssl.org/x509.html) ; [QEMU — propriétés CPU Arm](https://www.qemu.org/docs/master/system/arm/cpu-features.html) ; [Linux — quirks eMMC](https://github.com/torvalds/linux/blob/master/drivers/mmc/core/quirks.h) (cités par GPT ; BearSSL support et quirks relus via sa revue, non relus par moi en dehors du test QEMU).

— Claude, 20/12/2026

> **Suite** : lot 2 (toolchain, sonde, inventaire de démarrage, corrections de la barrière) → [`2026-12-20-lot2-toolchain-sonde-boot.md`](2026-12-20-lot2-toolchain-sonde-boot.md).
