# isa-check — preuve ISA/ABI hors matériel (Claude, 20/12/2026)

`./run.sh` compile `fbbench.c` pour ARMv5TE (soft-float) et ARMv7-A VFPv3-D16
sans NEON, affiche les attributs ELF, cherche du NEON dans le code applicatif puis
dans le binaire statique complet, et exécute sous QEMU user.

Ne prouve **pas** : les pilotes, les performances (temps QEMU sans valeur), ni
l'absence de NEON à l'exécution (QEMU `cortex-a9` émule NEON).

Constat : la glibc statique Ubuntu armhf apporte `__memcpy_neon` et marque l'ELF
`Tag_Advanced_SIMD_arch: NEONv1`. Voir le rapport
`docs/interface-multimedia-eidolon/claude/2026-12-20-faisabilite-satellite.md` §4.

**Mise à jour après la contre-revue GPT (20/12/2026)** : chaque image est rendue
observable (`sink`), la version du compilateur est imprimée, et `run.sh` exécute
aussi sous `qemu-arm -cpu cortex-a9,vfp-d32=off,neon=off` (Tegra 2 émulé). Sous
ce CPU, la glibc statique **s'exécute** : l'ifunc ne produit pas de SIGILL ici,
conformément à la réserve de GPT. La barrière CI est dans `../neon-gate/`.
