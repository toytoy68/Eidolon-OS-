# neon-gate — barrière ISA/ABI fail-closed (prototype, Claude 20/12/2026)

Répond au point P1 « plan CI non-NEON » de la contre-revue GPT sur la PR #3.

- `isa_gate.py --profile tegra2|armv5te|omap3 CHEMIN…` : examine tous les ELF d'un
  fichier ou d'un répertoire (racine d'initramfs). Codes : 0 conforme, 1 non
  conforme, 2 outil manquant. Aucun ELF trouvé = échec.
- `isa_gate.py --profile tegra2 --run-qemu ELF` : exécution sous CPU émulé
  (`cortex-a9,vfp-d32=off,neon=off` pour Tegra 2, `arm926` pour ARMv5TE).
- `test.sh` : 20 attentes (22 avec `MUSL_ROOT`), positives et négatives. Exemples :
  objet NEON réel, registre d20, ELF sans attributs, ELF tronqué, ELF x86, initramfs
  mixte, outil manquant, SIGILL sous QEMU Tegra 2, musl armhf.

Limites : le désassemblage est heuristique (faux positifs possibles sur des données
dans `.text`, à traiter par une liste blanche SHA-256 justifiée). Faux négatifs
possibles sur des instructions non listées. QEMU user ne valide ni le noyau, ni les
pilotes, ni les performances. Résultat de référence (Ubuntu 24.04, gcc 13.3,
QEMU 8.2.2, musl 1.2.4 armhf Ubuntu) : toutes les attentes vérifiées.
