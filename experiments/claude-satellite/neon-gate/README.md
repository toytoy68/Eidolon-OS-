# neon-gate — barrière ISA/ABI fail-closed (prototype, Claude 20/12/2026, v2)

v2 : corrige les trois défauts relevés par GPT sur la PR #3 (parcours non
fail-closed, liste blanche non limitée, SIGILL non distingué). Détails et
politique : en-tête de `isa_gate.py` et
`docs/interface-multimedia-eidolon/claude/2026-12-20-lot2-toolchain-sonde-boot.md` §1.

- `isa_gate.py --profile tegra2|armv5te|omap3 [--allowlist F] [--musl-rt-libc LIBC_A] CHEMIN…`
  codes : 0 conforme, 1 non conforme, 2 outil/usage.
- `isa_gate.py --profile P --run-qemu ELF --expect ok|sigill [--qemu-bin B]`
  codes : 0 attendu, 1 contraire, 2 outil, 3 indéterminé. Modèles :
  `cortex-a9,vfp-d32=off,neon=off` (Tegra 2), `arm926,vfp=off` (ARMv5TE sans VFP),
  `cortex-a8` (OMAP3).
- `MUSL_SYSROOTS=<sortie de ../toolchain/build-sysroots.sh> ./test.sh --require-musl`
  → 42 attentes (référence : 42/42, gcc 13.3, binutils 2.42, QEMU 8.2.2).

Ne qualifie que l'ISA/ABI : ni l'absence de capacités d'écriture d'une image (R10),
ni le noyau, ni les pilotes. Heuristique : pas une preuve d'absence.
