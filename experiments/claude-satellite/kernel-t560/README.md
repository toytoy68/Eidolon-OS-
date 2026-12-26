# Noyau et image RECOVERY de mire — Samsung SM-T560 « gtelwifi »

Claude, 25/12/2026. Cible **indépendante** du GT-N5110 : aucune source, configuration ni
image konawifi n'est réutilisée. **Rien ici n'autorise un flash** (R11 : accord explicite
de toytoy au moment même, après la checklist du lot 8).

## Provenance

| Élément | Valeur |
|---|---|
| Source | `github.com/codeworkx/gtelwifi_kernel_kitchen` @ `7890f2f4811780b56d4d438fb2f06ddb1cc9d571`, dossier `kernel/` (Linux 3.10.17, BSP Spreadtrum/Samsung) |
| Base de config | `gtelwifi-dt_hw07_defconfig` (celle du `boot.sh` de la même source) |
| Config de mire | `config-mire-t560`, sha256 `6fa6a98f…a3486ee1` |
| Correctif | `patches/0001-eidolon-mire-t560-gcc9.patch`, sha256 `92b5cd73…f236b60` |
| Chaîne | `arm-linux-gnueabi-gcc-9` 9.5.0 (Ubuntu) |
| zImage | `cd8fd788bf5121c075da24d966c944a8a13839b7856abf2cadb05f10aa79900f`, 1 787 632 o, **reproductible** (deux dossiers différents, `SOURCE_DATE_EPOCH`) |

**Non vérifié** : que cette source soit identique au paquet Samsung OSRC du firmware
installé (`T560XXU0APL1`, noyau `3.10.17-1157403`). Recoupement possible : télécharger
le paquet « SM-T560 » sur opensource.samsung.com et comparer les arbres.

## Configuration

Retirés : bloc/MMC (aucun accès eMMC possible), réseau, son, modules, Android, BT/WLAN,
debugfs, KSM, SIPC (IPC modem), ION. `CMDLINE` vide, IKCONFIG + gzip, `kconfig_gate` OK.
Gardés : `FB_SCX30G` (sprdfb, panneau NT51017 BOE en mode vidéo), `TOUCHSCREEN_ZT7554_TS`
(`sec_touchscreen`), chargeur SMB358 + MUIC SM5504 + jauge, thermique, chien de garde
(alimenté par un fil noyau, `sprd_wdt_sys.c`).

## Garde-fous matériels ajoutés au correctif (vérifiés par `build.sh`)

- **Tactile** : `zt7554_ts.c` met à jour le micrologiciel du contrôleur au démarrage si la
  version embarquée est plus récente ou si l'identifiant diffère. Désactivé : aucune
  écriture de la flash du contrôleur, ni au démarrage ni par sysfs.
- **eFuse/OTP** : `sprd_otp/core.c` permet de programmer des eFuses (irréversible) depuis
  l'espace utilisateur. Écriture refusée (`-EPERM`) ; la lecture reste (étalonnages ADC/jauge,
  le pilote ne peut pas être retiré : symboles requis).

## Image RECOVERY (`mkrecovery_t560.py`) et profil `sprd`

Android v0, page 2048, base 0, noyau +0x8000, ramdisk +0x01000000, étiquettes +0x100,
seconde 0 (adresse 0x00F00000), nom vide, mot `header_version` = `dt_size`, puis un dt.img
« SPRD » v1 : une entrée par DTB gtelwifi rev 2, 3, 4, 5, 6, 9, 10, 11 de **notre**
construction (la sonde a vu la révision 000a = 10), `/chosen/bootargs` = ligne Eidolon.
Format recoupé avec `denizkoekden/gtelwifi-mainline` (`buildkit/mkimage.py`, testé sur
matériel par son auteur). Pas de signature : ce dépôt indique que le chargeur n'en vérifie pas.

`kconfig_gate.py --profile sprd` : adresses du profil, dt_size non nul, dt.img contrôlé entrée
par entrée (puce 8830, SoC 0x20000, révisions uniques, contiguïté, aucun octet caché, bootargs
de chaque DTB = `--cmdline`), plus tous les contrôles v0 (config embarquée, zImage, ramdisk,
empreinte finale). `test_sprd.sh` : 20/20.

Ligne proposée : `console=tty0 ro rdinit=/init sat.rotation=90 sat.swap_xy sat.invert_y sat.fbpan`
(paysage 1280×800 ; paire tactile vérifiée par `hal/test_t560.c` ; `sat.fbpan` : voir lot 8).

Image de test (initramfs ARMv7 141 314 o) : 2 361 344 o, sha256
`b23f316f6fd997bdd3657f5839a2955d200a77c485b884d4776eb6fcf0d0d411`, reproductible. Tient
dans RECOVERY (16 MiB). **Non finale** : à reconstruire et recontrôler juste avant un flash.

## Usage

```
git clone https://github.com/codeworkx/gtelwifi_kernel_kitchen K && git -C K checkout 7890f2f4…
./build.sh K OUT
python3 mkrecovery_t560.py OUT/zImage initramfs-armv7-d16.cpio.gz "LIGNE" recovery.img OUT/dtb/*.dtb
python3 ../kconfig/kconfig_gate.py --config OUT/obj/.config --cmdline "LIGNE" --bootimg recovery.img \
   --initramfs-sha256 … --zimage-sha256 … --profile sprd --bootimg-sha256 …
```
