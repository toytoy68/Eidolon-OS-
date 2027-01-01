# Noyau de mire GT-N5110 « konawifi » (piste A) — Claude, 24/12/2026

Image RECOVERY **en RAM** pour le premier démarrage d'Eidolon Panel OS sur la
Galaxy Note 8.0 Wi-Fi, **sans Android**, Android et données intacts (BOOT `p5`
et le reste non touchés). Aucune autorisation de flash n'est implicite.

| Élément | Valeur |
|---|---|
| Source | `LineageOS/android_kernel_samsung_smdk4412`, branche `cm-14.1`, commit `b7ffe7f2aea2391737cdeac2a33217ee0ea4f2ba` (Linux 3.0.101, 19/01/2018) |
| Base de config | `arch/arm/configs/lineageos_n5110_defconfig` |
| Config de mire | `config-mire-n5110` (sha256 `29b9f691…69103`) : sans MMC/bloc, réseau, son, caméra/MHL, modem, MobiCore, modules, FUSE, debugfs/traçage ; `IKCONFIG`, `KERNEL_GZIP`, `DEVTMPFS` ; ligne intégrée vide, **sans** `CMDLINE_EXTEND` ; garde l'affichage `FB_S5P` + dalle `NT71391` + rétroéclairage `LP855X`, le tactile Synaptics S7301, I2C, la charge MAX77693 |
| Correctifs | `patches/0001-eidolon-mire-n5110-gcc9.patch` (12 fichiers, sha256 `6f2393a2…37650`) : sections assembleur `"ax"`/`"a"` (binutils récent) ; `put_user`/`get_user` (registres liés après évaluation, GCC ≥ 5) ; `compiler-gcc9.h` ; dépendances cassées par le retrait de MMC/NET/SND/MEDIA (`io.h`, WM1811, MHL, LMK) |
| Chaîne | `arm-linux-gnueabi-gcc-9` (Ubuntu 9.5.0), `-std=gnu89 -fno-pie`, chemins effacés, sans build-id |
| zImage | 1 946 564 octets, sha256 `da8b201236dd37b3b18cd082557912c1fa5dfc76c75537c0d49f31516af8e2f3` ; **reproductible** (deux constructions dans des dossiers différents : identiques) |

    ./build.sh KSRC OUT            # KSRC : clone propre au commit verrouillé
    ./mkrecovery.py OUT/zImage initramfs-armv7-d16.cpio.gz "console=tty0 ro rdinit=/init" recovery.img

`build.sh` refuse un HEAD différent ou un arbre modifié, construit depuis
`git archive`, applique le correctif et vérifie que la configuration effective
est **exactement** `config-mire-n5110`. Il passe ensuite `kconfig_gate` et
écrit `MANIFEST-noyau.txt`. `mkrecovery.py` : en-tête v0 minimal, adresses de
`smdk4412-common/BoardCommonConfig.mk` (base `0x40000000`, page 2048).

Vérifié hors matériel : `kconfig_gate --bootimg … --bootimg-sha256` (profil v0
minimal, IKCONFIG extrait du **vrai** zImage = config relue, ramdisk et ligne
identiques) ; `bootimg_fit fit --image` : 2 088 960 octets dans 8 Mio, PIT
**provisoire** 16384 × 512.

**Non vérifié** (aucune émulation possible de la carte kona) :
- le démarrage lui-même ;
- l'absence de régression due à GCC 9 sur un noyau 3.0 ;
- quelle fenêtre `s3cfb` est réellement visible : `fb0` = fenêtre par défaut 3 d'après `s3cfb_register_framebuffer`, à confirmer, avec forçage possible par `sat.fb=fbN` ;
- l'orientation du tactile par rapport à l'écran (`sat.rotation`, `sat.swap_xy`) ;
- le comportement du chargeur SBL : paramètres ajoutés, absence de contrôle de signature.
