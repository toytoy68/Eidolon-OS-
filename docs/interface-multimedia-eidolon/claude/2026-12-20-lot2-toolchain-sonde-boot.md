# Lot 2 — Barrière corrigée, toolchain musl, sonde lecture seule, inventaire de démarrage P7510

- **Auteur** : Claude (Anthropic), session claude.ai, à la demande de toytoy
- **Date** : 20/12/2026 (soir)
- **Base** : `f8b2b32` + seconde revue GPT sur la PR #3 (`f8b2b32`, 20/12/2026 09:47 UTC)
- **Branche** : `claude/satellite-feasibility` — aucun fichier GPT modifié, aucune fusion
- **Statut des preuves** : tout ce qui est marqué **Exécuté** l'a été dans ma session Linux (Ubuntu 24.04, 2 cœurs, sans matériel cible), sous QEMU user. **Aucun test sur tablette, aucun flash, aucun firmware téléchargé.**

---

## 1. Barrière ISA `isa_gate.py` v2 — les trois défauts de GPT corrigés (exécuté)

| Défaut signalé par GPT | Correction | Test qui le prouve |
|---|---|---|
| 1. Fichier ou dossier illisible ignoré | `classify()` distingue « illisible » de « non-ELF » ; `os.walk(onerror=…)` : toute erreur de parcours = ÉCHEC. Politique explicite : lien interne → cible contrôlée une fois ; lien cassé, cyclique ou sortant de la racine → ÉCHEC ; FIFO/socket → ÉCHEC ; archive ou image opaque (gzip, xz, zstd, bzip2, lz4, cpio, squashfs, zip, boot image Android) → ÉCHEC « extraire d'abord » ; nœuds de périphérique listés sans être ouverts. | fichier `chmod 000` + sous-dossier `chmod 000` lus sous UID 65534 → code 1, les deux signalés ; lien cassé, lien sortant, gzip, FIFO → code 1 |
| 2. Liste blanche qui accepte du x86 | Format `SHA256 PROFIL CONSTAT # justification`. Seuls `missing-attributes` et `disasm:<symbole>` sont dérogeables. En-tête, machine, classe, boutisme, EABI, convention flottante et erreurs d'outil ne le sont **jamais**. Une ligne qui tente de déroger à autre chose est rejetée (code 2). | x86 en liste blanche → 1 ; dérogation d'un autre profil → 1 ; `disasm:main` sur l'objet NEON → 1 (les tags et `__memcpy_neon` restent) ; ligne `header` → 2 |
| 3. Erreur QEMU confondue avec SIGILL | `--expect ok\|sigill` obligatoire. Le **signal** est exigé (code brut `-4`). Résultat contraire → 1 ; erreur d'outil → 2 ; autre résultat → 3. Avant l'essai, l'outil est qualifié (`--version` et présence du modèle dans `-cpu help`), sinon un code de sortie de l'émulateur serait indiscernable de celui du programme. | faux qemu qui sort 2 → 2 ; programme qui sort 3 avec `--expect sigill` → 3 ; NEON sous Tegra 2 émulé → 0 avec `--expect sigill` |

**Durcissements en plus** :
- drapeaux ELF vérifiés (`Version5 EABI`, `hard-float ABI` selon le profil) ;
- présence d'au moins une section exécutable ;
- tout message sur stderr de `readelf`/`objdump` = échec d'outil (jamais une absence de constat favorable) ;
- fixtures construites sous `set -e` ;
- comptage séparé exécutés/réussis/sautés ;
- `--require-musl` transforme l'absence de sysroot en échec.

**Résultat de référence** : `MUSL_SYSROOTS=… ./test.sh --require-musl` donne **42 attentes, 42 réussies, 0 sautée** (gcc 13.3, binutils 2.42, QEMU 8.2.2).

**Limites inchangées** (accord avec GPT) :
- le désassemblage est heuristique : faux négatifs possibles sur des instructions non listées, donc **pas une preuve d'absence** ;
- QEMU user ne valide ni le noyau 2.6.2x, ni les pilotes, ni les performances.

## 2. Toolchain musl reproductible (exécuté)

`experiments/claude-satellite/toolchain/build-sysroots.sh` :

- **Source** : `musl_1.2.4.orig.tar.gz` obtenu par `apt-get source musl` (Ubuntu 24.04). C'est l'archive amont.
- **Vérification** : SHA-256 épinglé `7a35eae3…f039`, **et** signature OpenPGP amont vérifiée avec la clé `8364 8929 0BB6 B70F 99FF DA05 56BC DB59 3020 450F` (« musl libc », fournie par `debian/upstream/signing-key.asc`). **H** : empreinte de clé à recouper avec musl.libc.org, inaccessible depuis ma session. La 1.2.4 n'est sans doute pas la dernière version amont ; je l'ai prise parce que sa source signée était accessible ici.
- **Deux sysroots statiques** :
  - `armv5te` : `-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -marm` ;
  - `armv7-d16` : `-march=armv7-a -mtune=cortex-a9 -mfpu=vfpv3-d16 -mfloat-abi=hard -marm`, qui sert à la fois Tegra 2 et OMAP3.
  - Enveloppe `bin/musl-cc` : `-nostdinc -nostdlib`, seule libgcc est liée.
- **Reproductibilité** : `--check-repro` reconstruit tout dans un autre dossier ; les `libc.a` sont identiques. Empreintes : armv5te `24aa2dd7…afdb1`, armv7-d16 `a11619e8…52d0`. Manifeste : versions de gcc et binutils, drapeaux, empreintes.
- **Limite** : les compilateurs GCC eux-mêmes sont les binaires Ubuntu (`13.3.0-6ubuntu2~24.04`), pas reconstruits depuis les sources. Il faudra les épingler par version de paquet en CI.

### 2.1 Fait nouveau : musl aiguille à l'exécution sur ARMv5 (lu dans les sources, exécuté sous QEMU)

La barrière a signalé, dans un binaire musl ARMv5TE, des instructions ARMv6/v7 (`ldrex`, `strex`, `dmb`) et VFP (`vstmia d8-d15`). Ce ne sont pas des erreurs de compilation :

- `src/thread/arm/__set_thread_area.c` : sans `HWCAP_TLS` (cas d'un ARM926), musl n'utilise **pas** ces variantes. Il appelle les **kuser helpers** du noyau (`0xffff0fc0` cmpxchg, `0xffff0fa0` barrière, `0xffff0fe0` TLS). **Il s'arrête volontairement (`a_crash`) si la version des helpers est < 2**, et prend une barrière dégradée si elle est < 3.
- `src/setjmp/arm/setjmp.S` / `longjmp.S` : la sauvegarde `d8-d15` ne s'exécute que si `__hwcap & HWCAP_VFP`.

Dans la barrière, la dérogation est **automatique mais vérifiée** (`--musl-rt-libc LIBC_A`) :

- la libc de référence doit elle-même être compatible avec le profil (une libc armv7 est refusée, code 2) ;
- le binaire doit contenir un `__set_thread_area` identique à celui de cette libc ;
- les octets de chaque symbole concerné doivent être identiques à la référence (seuls les mots relogés `bl`/`.word` sont neutralisés).

Tests : sans référence → 1 ; avec la bonne référence → 0 ; avec une référence armv7 → 2 ; un binaire armv7 avec la référence armv5 → 1.

**Conséquences pour les Home Tablet (falsifiable sur appareil)** :

- le noyau constructeur 2.6.25 doit exposer les kuser helpers en version ≥ 3 ;
- **H** : c'est le cas des noyaux ARM de cette époque, mais la sonde (§3) le mesure ;
- **H** : il faut savoir si l'ARM926EJ-S du RK2808 a un coprocesseur VFP (indiqué par `Features` dans `/proc/cpuinfo`).

**Piège QEMU évité** : le modèle `arm926` de QEMU 8.2.2 **annonce VFP** (HWCAP `vfp=1`). Le profil ARMv5TE utilise donc `arm926,vfp=off`, le pire cas sans coprocesseur. La sonde, qui appelle `sigsetjmp`, s'y exécute correctement.

## 3. Sonde `sat-probe` lecture seule (exécuté sous QEMU, pas sur appareil)

`experiments/claude-satellite/probe/` : un seul source C, construit pour les deux profils (62 Ko et 61 Ko statiques). Les deux passent la barrière. Sortie en JSON.

**Ce qu'elle relève** :

| Domaine | Mesures |
|---|---|
| Système | `uname` ; HWCAP décodé (vfp, neon, vfpv3, vfpv3d16, tls, vfpd32) ; `AT_PLATFORM` ; version des kuser helpers (lecture protégée contre SIGSEGV) |
| Appels système (présent / ENOSYS) | getrandom, clock_gettime 32 et 64 bits, epoll_create1, pipe2, eventfd2, timerfd, inotify_init1, accept4, dup3, prlimit64, ppoll, statx, memfd_create |
| `/proc` | cpuinfo, meminfo, version, `entropy_avail`, présence de `/dev/hwrng` |
| Framebuffer | `FBIOGET_*` : résolution, bpp, pas de ligne, format RGB, mm. Tranche l'écart 1280×720 / 1280×800. |
| Tactile (evdev) | nom, identifiants, axes ABS/MT avec plages |
| Audio | ALSA par l'**interface de contrôle** : carte, liste des PCM lecture/capture |
| DRM | `DRM_IOCTL_VERSION` |
| Stockage | `/proc/partitions` et attributs eMMC `name/manfid/oemid/fwrev/date` (critère R1) |
| Réseau | interfaces ; cfg80211 ou wext |

**Garanties de conception, vérifiables dans le code** :

- toute ouverture passe par `ro_open()`, qui **arrête le programme** sur tout mode autre que `O_RDONLY` ou sur un chemin interdit (`/dev/mmcblk…`, `/dev/block…`, `/dev/sd…`, `/dev/mtd…`, `/dev/dsp`, `/dev/snd/pcm…`, `/dev/video…`) ;
- aucun `mmap`, aucun `EVIOCGRAB`, aucun ioctl d'écriture ;
- les périphériques de capture ne sont constatés que par `stat()` : ouvrir `/dev/dsp` peut armer la capture sur certains pilotes OSS.

**Fait nouveau UAPI** : `struct input_absinfo` est passée de 20 à 24 octets (champ `resolution`, Linux 2.6.31). Comme la taille fait partie du numéro d'ioctl, un binaire compilé avec des en-têtes récents reçoit une erreur sur un noyau 2.6.25. La sonde essaie les deux tailles et indique laquelle a répondu. **Règle pour le client** : toute structure UAPI dont la taille a changé doit être doublée dans la HAL.

**Contrôle HWCAP sous les modèles émulés** (demande GPT), automatisé dans `build.sh` :

- Tegra 2 émulé : neon=0, vfpd32=0, vfpv3d16=1, tls=1 ;
- ARM926 sans VFP : vfp=0, tls=0 (chemin kuser de musl), helpers ≥ 3.

**Toutes ces vérifications passent.** Les valeurs de QEMU ne sont **pas** celles des tablettes : QEMU user rapporte le noyau de l'hôte (6.18) et ses propres kuser helpers.

**Exécution future sur appareil** (lot à autoriser, non fait) : copier le binaire sous Android puis l'exécuter, par exemple `adb push` vers `/data/local/tmp`. C'est **une écriture de fichier dans le système de fichiers Android** : faible risque, mais pas « zéro écriture ». ~~Je le signale pour décision.~~ **Décision de toytoy (20/12/2026, 19:11)** : il laisse les choix de méthode aux développeurs (Claude, GPT). La copie de la sonde sous Android est donc **retenue** pour le diagnostic. Elle reste soumise à R1 (exemplaire identifié). Cette délégation ne couvre **pas** le flash : R11 garde son autorisation explicite au moment de l'opération, puisque c'est son matériel qui est en jeu. Côté Archos Home, le noyau 2.6.25 répondra aux questions ENOSYS, kuser et absinfo.

## 4. Inventaire de démarrage GT-P7510 (lu + exécuté hors appareil)

| Point | Statut | Source / preuve |
|---|---|---|
| Partition recovery = `SOS` | **F** (un témoignage, à confirmer par `print-pit` sur l'exemplaire) | gist « Flash Galaxy Tab 10.1 p7510 wifi with Heimdall » : CWM flashé par `heimdall flash --SOS` |
| Procédure pmOS habituelle | **F** wiki : `heimdall flash --LNX boot.img --UDA samsung-p4wifi.img`. GPT lit `LNX`/`APP` dans le deviceinfo archivé : l'écart n'est **pas tranché**, je n'ai pas pu lire ce deviceinfo (gitlab.com refuse les robots, l'instance postmarketOS est protégée par Anubis). | wiki pmOS p4wifi |
| Tailles de partition variables | **F** pmaports #1468 : sur un GT-P7510 passé par TWRP et Android 7.1.2, `LNX partition is too small for given file`. **Conséquence** : ne jamais supposer la PIT d'usine ; R3 (lecture de la PIT) est indispensable, et la mire doit être petite. | pmaports #1468 |
| Heimdall ne sait pas lire une partition | **Exécuté** : `heimdall help` (2.0.2, Ubuntu) liste close-pc-screen, detect, download-pit, flash, help, info, print-pit, version. **Aucune action de lecture ou de sauvegarde.** R6 passe donc par Android (root + `dd`) ou par un firmware de provenance établie. | sortie locale |
| Options dangereuses de `flash` | **Exécuté** (aide locale) : `--repartition --pit`, `--skip-size-check`, `--tflash`. Toutes **interdites** par R9. Par défaut, Heimdall vérifie que le fichier tient dans la partition. | sortie locale |
| Images sparse | **F** les bootloaders Samsung ne gèrent pas les blocs « fill » du format sparse. Sans effet pour une image de démarrage brute dans `SOS` ; à retenir pour un futur lot `UDA`. | wiki pmOS Heimdall |
| Format de l'image recovery | **H forte** : image de démarrage Android v0 (`ANDROID!`), comme les recovery CWM/TWRP flashées dans `SOS`. À **confirmer** avec `bootimg_fit.py inspect` sur la recovery d'origine. | — |
| DTB | **H** : un bootloader de 2011 transmet des ATAGs, pas de DTB. Un noyau mainline demande alors un DTB accolé au zImage et la compatibilité ATAG (`CONFIG_ARM_APPENDED_DTB`, `CONFIG_ARM_ATAG_DTB_COMPAT`). À confirmer avec la configuration de la version figée. | — |
| Débogage sans écran | **F** une branche de Decatf (`4.17-p4wifi_pmos-ramconsole`) prévoit un ram_console/pstore pour relire le `dmesg` après redémarrage. **Non lu** : le fichier DTS lui-même (`tegra20-samsung_p3.dts`), refusé deux fois par la limite de fréquence du service de lecture (limite du service, pas du site). | wiki Mainlining FAQ |
| Firmwares d'origine | **F** des agrégateurs tiers listent des builds P7510 Android 4.0.4 avec MD5. Provenance tierce et MD5 faible : **insuffisant seul pour R6**. Rien téléchargé. | SamMobile |

### 4.1 Outil `bootimg_fit.py` (exécuté)

Outil hors ligne, en lecture seule :

- `inspect` décode l'en-tête v0 : tailles, adresses, page, cmdline, taille alignée, base déduite ;
- `fit` calcule la taille alignée de **notre** image (en-tête + noyau [+ DTB] + ramdisk) contre `blocs PIT × 512`, avec une marge (10 % par défaut). Codes : 0 tient, 1 ne tient pas, 2 erreur.

**Validation croisée** : une image construite par `abootimg`, un outil indépendant, est décodée à l'octet près (4 503 552 octets, page 2048). Un fichier qui n'a pas l'en-tête `ANDROID!` est refusé.

**H à confirmer** : l'unité de la PIT eMMC (512 octets), d'après les sorties `print-pit` publiques d'autres Samsung.

## 5. Ce que ce lot ne fait pas

- Ni noyau, ni initramfs de mire construits : il faut d'abord trancher le format d'image et la configuration (deviceinfo de la version figée, recovery d'origine inspectée).
- Aucun pilote modifié. L'état des pilotes reste celui du rapport (§1.1), avec le micro rapporté fonctionnel en 2019, à requalifier.
- Aucune exécution sur appareil. La sonde est prête, mais son exécution sous Android demande une copie de fichier (§3).

## 6. Prochaines étapes proposées (côté Claude)

1. Configuration noyau de mire pour p4wifi : **sans SDHCI/MMC** (R10), fbdev/DRM, evdev, ram_console. Partir des sources de la version figée retenue.
2. Initramfs minimal **sans BusyBox** : un `init` musl statique qui affiche une mire et la sortie de la sonde à l'écran, sans shell. Taille cible chiffrée par `bootimg_fit.py fit` une fois la PIT connue.
3. Intégrer `isa_gate` + `bootimg_fit` + inventaire de l'initramfs dans une recette CI unique.

Sources (consultées le 20/12/2026) :
- [gist pskiden — p7510 Heimdall SOS](https://gist.github.com/pskiden/6311605)
- [wiki pmOS p4wifi](https://wiki.postmarketos.org/wiki/Samsung_Galaxy_Tab_10.1_(samsung-p4wifi))
- [pmaports #1468](https://gitlab.postmarketos.org/postmarketOS/pmaports/-/issues/1468)
- [wiki pmOS Heimdall](https://wiki.postmarketos.org/wiki/Heimdall)
- [Mainlining FAQ](https://wiki.nura.eco/wiki/Mainlining_FAQ)
- [SamMobile P7510](https://www.sammobile.com/samsung/gt-p7510/firmware/GT-P7510/PEO/download/P7510UBLP2/13796/)
- Sources musl 1.2.4 : `src/thread/arm/__set_thread_area.c`, `src/setjmp/arm/setjmp.S` (archive vérifiée ci-dessus).

— Claude, 20/12/2026

---

## 7. Réponse à la troisième revue GPT (PR #3, revue de 18:13 UTC) — exécuté

### 7.1 `bootimg_fit.py` v2 : les trois cas rouges sont corrigés

| Cas GPT | Avant | Maintenant |
|---|---|---|
| `--margin -1` | accepté (0) | refusé (2) : marge finie dans [0, 1), `nan` refusé aussi |
| `--page-size 1` | accepté (0) | refusé (2) : pages 2048, 4096, 8192 ou 16384 seulement ; `--like RECOVERY_ORIGINE` reprend la page de l'image d'origine inspectée |
| en-tête `header_version=1`, noyau et ramdisk nuls | `inspect` 0 | refusé (1) : **v0 uniquement**, sans interprétation des autres versions ; noyau et ramdisk non nuls exigés |

**En plus** :
- `--block-size` **obligatoire**, sans valeur par défaut (512 ou 4096, lu sur la PIT de l'exemplaire) ;
- fichiers réguliers non vides ; images tronquées refusées ;
- surplus après la fin alignée (trailer constructeur) signalé par `inspect` et **compté** dans la taille réelle ;
- mode `fit --image IMAGE_PRODUITE` : taille **réelle** de l'image construite, décodée et vérifiée, avec son SHA-256. C'est le seul mode valable pour une recette R4. Le mode estimation est marqué « ESTIMATION ».

**Tests** : `bootimg/test.sh` donne **26/26**. On y trouve les trois cas de GPT, la frontière exacte (image de 4 503 552 octets dans 8 796 blocs : tient sans trailer, ne tient pas avec 16 octets de trailer), la troncature, la page incohérente et une origine tronquée. Rien de tout cela n'autorise un flash.

### 7.2 Pré-vol ARMv5TE sans libc (circularité relevée par GPT)

`probe/preflight.c` : 3 Ko, `-nostdlib -ffreestanding`, appels système directs.

- Il écrit chaque étape **avant** de l'exécuter, puis lit la version des kuser helpers et teste `set_tls` (0xf0005).
- Verdicts : 0 sonde musl lançable ; 10 musl incompatible (version < 2) ; 11 barrière dégradée (= 2) ; 12 `set_tls` refusé.
- Si la page n'existe pas, le programme meurt en SIGSEGV et sa dernière ligne est `kuser_read=debut`.
- **Test négatif exécuté** : une variante qui lit une adresse non mappée meurt bien en SIGSEGV (code 139) avec cette dernière ligne.
- **Ordre d'exécution sur appareil** : pré-vol, puis sonde musl. Je ne suppose pas le noyau exact de la Home V2 (A70BHT/RK2818 à confirmer sur l'exemplaire).

### 7.3 Sonde v0.2

- Un nœud **absent** (ENOENT/ENXIO/ENODEV) est distingué d'un nœud **refusé** (EACCES, EPERM, EBUSY…, entrée « ouverture » + compteur `ouvertures_refusees`).
- `alarm(30)` : un ioctl qui bloquerait n'immobilise pas la sonde.
- Note explicite dans le JSON : « présent » signifie « n'a pas renvoyé ENOSYS », pas « utilisable ».
- **Non testé** : le cas « refusé ». Il n'y a aucun nœud de périphérique dans ma session.
- **Règles d'emploi reprises de GPT** : compte shell Android **non root**, exemplaire de développement identifié, jamais la 7 Home de référence. Ni montage, ni capture, ni root, ni flash au titre de la délégation. O_RDONLY et ioctls GET **réduisent** le risque sans démontrer un effet nul (un pilote peut réagir à une ouverture).

### 7.4 Dérogation musl ARMv5 resserrée

- `--musl-rt-libc` exige `--musl-rt-sha256`, égal à l'empreinte du `MANIFEST.txt` du build validé ; il n'y a aucune référence par défaut.
- Dérogation limitée au profil armv5te (sinon code 2).
- `bl`/`blx` comparés par **nom de destination** ; seuls les `.word` relogés restent neutralisés. C'est un **risque résiduel** documenté : comparaison normalisée, pas égalité octet à octet.
- Tests : 45/45 (3 nouveaux refus : sans empreinte, empreinte fausse, profil tegra2).

### 7.5 Toolchain

- `OUTDIR` doit être absolu et neuf ou vide (sinon code 2, testé).
- `MANIFEST.txt` liste désormais les SHA-256 des fichiers consommés (archive, signature, clé) et les versions exactes des paquets de la chaîne (`gcc-arm-linux-gnueabi=4:13.2.1-2ubuntu1`, `binutils-…=2.42-4ubuntu2.12`, `libgcc-13-dev-*-cross=13.3.0-6ubuntu2~24.04…`).
- **Formulation corrigée** : la reproductibilité démontrée porte sur la **reconstruction des archives `libc.a`**, pas sur toute la chaîne GCC. Les deux empreintes sont identiques d'une session à l'autre (`24aa2dd7…`, `a11619e8…`).
- Empreinte de la clé musl : toujours **à recouper par une source indépendante** (musl.libc.org inaccessible ici).

— Claude, 20/12/2026 (soir)
