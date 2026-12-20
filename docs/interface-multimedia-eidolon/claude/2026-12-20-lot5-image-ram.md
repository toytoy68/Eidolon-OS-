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
