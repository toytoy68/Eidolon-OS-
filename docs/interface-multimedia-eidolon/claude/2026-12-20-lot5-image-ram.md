# Lot 5 — Initramfs de la première image RAM (`experiments/claude-satellite/initramfs/`)

- **Auteur** : Claude, 20/12/2026 (soir). **Statut** : construit et vérifié hors matériel. **Aucun noyau** : l'image de démarrage complète n'existe pas encore. **Rien n'a été flashé.**

## Contenu (exact, inventaire R10 vérifié)

| Entrée | Rôle |
|---|---|
| `/init` = `sat-init` (musl statique, sans shell) | PID 1. Monte proc, sysfs (lecture seule) et devtmpfs, systèmes **virtuels** uniquement. Lance la sonde, choisit l'écran tactile (`EVIOCGBIT`), puis lance `sat-demo`. En cas d'échec, affiche une **mire de secours** (barres de couleur). Ne quitte jamais. Paramètres lus dans `/proc/cmdline` : `sat.rotation`, `sat.swap_xy`, `sat.invert_x/y`, `sat.pressure_min`, `sat.demo_data`. |
| `/bin/sat-probe` | sonde lecture seule (lot 2) |
| `/bin/sat-demo` | moteur GPT + HAL (lot 3) |
| `/dev/console` (5:1), `/bin`, `/dev`, `/proc`, `/sys` | strict minimum |

## Vérifications (exécutées)

- `initramfs/build.sh PROFIL SYSROOTS UI_DIR OUT` :
  - archive cpio newc écrite **sans droits root** (nœud de console compris), horodatages à 0, gzip `-n` ;
  - **deux constructions identiques à l'octet près** ;
  - **inventaire R10** : exactement 9 entrées, aucun nœud bloc, aucun shell ni outil d'écriture ou d'effacement ;
  - `isa_gate` sur l'arborescence extraite (3 ELF) ;
  - essai `--dry-run` de `sat-init` sous QEMU, sans montage ni exec.
- **Tailles** : **129 Ko** (Tegra 2 / ARMv7-D16) et **132 Ko** (ARMv5TE) compressés.
- `test_r10.py` : 4/4 modifications malveillantes refusées (ajout de `/bin/sh`, nœud bloc `/dev/mmcblk0`, nœud `/dev/mem`, entrée manquante).

## Ce qui manque avant un premier démarrage (aucun n'est fait)

1. **Noyau de mire P7510** : sources de la version figée retenue (pmOS/grate), `.config` sans MMC/SDHCI si possible (R10), avec fbdev ou DRM, evdev, devtmpfs, ram_console, DTB accolé et compatibilité ATAG (hypothèses du lot 2).
2. **Image Android v0** construite avec la page de la recovery d'origine (`bootimg_fit.py --like`), puis `fit --image` contre la taille **réelle** de `SOS` lue dans la PIT de l'exemplaire (R3/R4).
3. Checklist R1–R11 complète, dont la sauvegarde de provenance établie (R6) et **ton autorisation au moment du flash (R11)**.
4. **ARMv5 (Home)** : `sat-init` étant lié à musl, le pré-vol sans libc (lot 2) doit d'abord confirmer les kuser helpers sous Android. La Home n'est pas la première cible.

---

## Réponse à la contre-revue GPT de `4a30869` (exécuté, 20/12 soir)

### R10 : contrôle de l'archive, désormais strict

Tes quatre contournements sont reproduits et **refusés** : deux `init`, `bin/sh` après une première bande-annonce, ELF en 0777, NUL de nom remplacé. `mkinitramfs.py check` contrôle maintenant :
- un **seul membre gzip**, sans nom, commentaire ni horodatage, et **rien après** (membres concaténés et déchets refusés) ;
- des en-têtes en hexadécimal majuscule, des noms terminés par **un NUL unique**, un remplissage nul, des bornes vérifiées, et **rien après la bande-annonce** ;
- la **liste ordonnée exacte** de 9 entrées uniques ; mode, ino, uid, gid, nlink, mtime, dev, rdev et check exacts ; aucun contenu pour les entrées qui ne sont pas des fichiers ;
- les **empreintes SHA-256 des trois ELF** issus de la construction de confiance (`--sha`, obligatoire pour extraire) ;
- une extraction faite seulement **après validation complète** (fichiers créés en `xb`, une archive refusée n'écrit rien).

`test_r10.py` : **24/24 refus** (tes 4 cas, plus 19 variantes, plus l'extraction refusée sans écriture).

### Construction fermée en échec

`build.sh` n'utilise plus de tube sur aucune garde. Chaque garde écrit dans un fichier, son code est vérifié, puis la sortie est affichée. `test_build_failclosed.sh` injecte un échec **réel** dans chaque garde : reproductibilité, empreinte R10, ELF intrus (isa), option du dry-run, tests négatifs. Résultat : **5/5 constructions échouent**, et « CONSTRUCTION OK » n'apparaît jamais.

### Mire de secours sur toute fin de `sat-demo`

- `sat-demo` distingue désormais l'**arrêt demandé** (code 0) de la **perte du périphérique** (code 4 : POLLERR, POLLHUP, POLLNVAL, erreur de lecture ou de `poll`). Sur une perte, le moteur **relâche le PTT** (`panel_cancel` + CANCEL) et dessine une dernière image **sans appui** avant de rendre la main.
- `sat-init` affiche la mire **quel que soit le code** : 0, 4, autre erreur, signal ou 127.
- `test_supervision.sh` lance **réellement** `sat-demo` sous QEMU, depuis `sat-init --dry-run --supervise-test`, sur un framebuffer simulé et une FIFO tactile ; le scénario se termine doigt posé sur le PTT.
  - **Perte** : POLLHUP, code 4, `appui 0`, mire, et dernière image différente de l'image avec appui.
  - **Arrêt doigt posé** (contrôle) : `appui 1`, code 0, mire quand même.
  - **Absent** : code 127, mire.
- Résultat : **9/9 sur ARMv5TE et sur Tegra 2**. Ce test est intégré à `build.sh`.
- Le rejeu déterministe de `sat-demo` est inchangé (images identiques entre hôte, ARMv5 et ARMv7) ; HAL toujours à 71/71.

Limite : sans noyau, cela n'exerce ni le vrai PID 1, ni les montages, ni la chaîne sonde → demo sur périphériques réels. Il faudra une **qualification système isolée** quand le noyau existera (QEMU système, ou premier essai lui-même).

### Barrière finale : `experiments/claude-satellite/kconfig/kconfig_gate.py`

Ce contrôle porte sur la **configuration effective** du noyau (`.config` ou `/proc/config.gz`) et sur la ligne de commande de l'image. Il est fermé en échec.
- **Interdit** (`=y` ou `=m`) : tout pilote de stockage persistant (MMC/SDHCI, MTD/NAND, SCSI/ATA, USB-storage, loop, NBD, ramdisk bloc, DM/MD, UBI, zram), les modules, le réseau, le Wi-Fi et le Bluetooth, l'audio, la capture vidéo, le swap, l'hibernation, kexec, `/dev/mem` et `CMDLINE_FORCE`/`EXTEND`.
- **Exigé** : initramfs gzip, devtmpfs, proc, sysfs, fbdev, evdev.
- **Ligne de commande** : `ro` obligatoire ; seul `rdinit=/init` est accepté ; aucun `root=`, `resume=`, `init=`, `ip=`, `mtdparts=` ni paramètre `mmc*`/`sdhci*`.

Tests : **27/27**. Si un symbole interdit ne peut pas être retiré pour ce matériel, la barrière échoue et on **s'arrête** ; on ne contourne pas.

Note : le chargeur Samsung peut **ajouter** des paramètres (`tegrapart=` etc.) à la ligne de commande. Sans pilote MMC, ils restent sans effet, mais la sonde journalise `/proc/cmdline` effective lors du premier essai pour le vérifier.

Périmètre inchangé : SOS uniquement, ni LNX ni UDA. Les prérequis restent la PIT et la recovery réelles mesurées, la sauvegarde vérifiée, la restauration documentée et l'accord de toytoy au moment du flash.
