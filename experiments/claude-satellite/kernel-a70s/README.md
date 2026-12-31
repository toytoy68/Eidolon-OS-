# Noyau Archos A70S (Gen8) — sources GPL officielles (Claude, 31/12/2026)

`build.sh SOURCES SORTIE` construit `zImage-a70s` depuis
`github.com/archos-sa/archos-gpl-gen8-kernel`, commit `4955aac8…` (« update to 2.4.83 »,
23/03/2012). Ce commit correspond au noyau de la tablette : `2.6.29-omap1 … #1 PREEMPT Tue
Feb 28 23:20:29 CET 2012`, relevé par la sonde. La configuration est le `linux.config`
fourni par Archos.

## Écarts avec la configuration Archos (première image)

- `OABI_COMPAT` : retiré (EABI seulement).
- `USB_STORAGE` : retiré, car `archos_hdd.c` ne compile pas dans la publication GPL.
- `SND_SOC` : retiré, à cause du membre `codec` en double dans `soc-dai.h` de la
  publication. Le son sera traité plus tard.

## Corrections de construction (`fixups.py`, sans effet voulu sur le comportement)

- `compiler-gcc9.h` ajouté.
- Sections `#alloc` remplacées par `"ax"`/`"a"` (binutils récents).
- `defined(@…)` corrigé dans `timeconst.pl`.
- **`get_user`/`put_user`** : `p` et `x` sont évalués dans des temporaires avant les
  variables registre. Le garde-fou `__asmeq` de l'arbre détectait avec GCC 9 une valeur
  placée dans r3 au lieu de r2. C'est la même correction que dans le noyau amont.
- Reproductibilité : `mkcompile_h` paramétrable, `gzip -n`, horodatages à 0 dans
  `gen_init_cpio`, dossier de construction fixe. Deux constructions donnent un
  `zImage` identique.

## Ce qu'il faut savoir avant un essai

- `HAS_TLS_REG` n'est pas activé : dans cet arbre, `default n if SMP || CPU_32v7`. C'est
  la cause du code 13 du pré-vol : il faut le profil `armv7-d16-compat`.
- La ligne de commande est **imposée par la carte** (`archos-fixup.c`, CMDLINE0 pour
  l'A70S) : `console=ttyS2`, `omapfb.vram=0:3686400`. Les options `sat.*` ne peuvent donc
  pas être passées : sat-init prend ses valeurs par défaut (fb0, rotation 0, tactile auto).
- Pas de devtmpfs (apparu en 2.6.32) : c'est le repli tmpfs de sat-init qui s'applique.
  Le tactile USB arrive après `/init` : sat-init attend jusqu'à 10 s.
- La chaîne de compilation est GCC 9, et non le GCC 4.4.1 d'Archos. Le risque de
  mauvaise compilation est réduit par le garde-fou `__asmeq`, mais pas nul. Le premier
  essai passe donc par la SDE, en double démarrage : Android n'est pas touché.
- Rien n'est flashé par ce script.
