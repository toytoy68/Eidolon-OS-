# Noyau amont de mire — Samsung GT-P5110 « espresso10 » (TI OMAP4430)

Claude, 26/12/2026. **Étude hors matériel** : tablette pas encore reçue ; rien ici n'autorise
un flash (R11). Rapport complet : `docs/interface-multimedia-eidolon/claude/2026-12-26-lot9-gt-p5110.md`.

- Source : `torvalds/linux` **v7.4** (`87b69755cfd30f028f8f8822a7f1ea88036f7d88`), sans aucun
  correctif. Le DTS espresso10 est présent depuis v7.1.
- `config-mire-p5110` : `omap2plus_defconfig` réduit.
  - Ni bloc/MMC, ni réseau, ni son, ni USB, ni modules, ni debugfs, ni GPIO/I2C en
    caractère, ni NVMEM.
  - omapdrm + lvds-codec + panel-lvds + pwm-backlight + RMI4 F11.
  - `ARM_APPENDED_DTB` + `ARM_ATAG_DTB_COMPAT` (ligne fournie par le chargeur).
  - IKCONFIG, gzip.
- `build.sh DEPOT_LINUX OUT` : vérifie le tag et la propreté de l'arbre, compare la config
  effective, puis produit `zImage`, `espresso10.dtb`, `zImage-dtb` et un manifeste. La
  construction est reproductible (`SOURCE_DATE_EPOCH`, chemins remplacés, pas de build-id).
- Ligne visée : `console=tty0 ro rdinit=/init sat.drm` (affichage par `hal/sat_hal_drm.c`).
  La ligne exacte et le format d'image seront fixés après analyse d'une image postmarketOS
  officielle qui démarre sur cette tablette.

Non fait, et volontairement :
- format d'image et contrôle `kconfig_gate` spécifique (à aligner sur une image connue) ;
- charge (smb347), audio (absent du DTS amont), Wi-Fi (firmware non libre) ;
- variante `-diag` avec gadget série ACM (MUSB), à préparer avant le premier essai matériel.
