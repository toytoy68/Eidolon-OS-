/* banc_no_hwcap_tls.S — point d'entrée de BANC seulement (Claude, 30/12/2026).
 * Efface HWCAP_TLS (bit 15 d'AT_HWCAP) dans l'auxv sur la pile, puis saute au
 * _start de musl : reproduit sous QEMU l'auxv d'un noyau 2.6.29 comme celui de
 * l'Archos A70S. Lier avec -Wl,-e,_banc_start. Jamais dans un binaire livré. */
	.text
	.arm
	.global _banc_start
_banc_start:
	ldr r0, [sp]            @ argc
	add r1, sp, #4
	add r1, r1, r0, lsl #2
	add r1, r1, #4          @ envp
1:	ldr r2, [r1], #4
	cmp r2, #0
	bne 1b                  @ r1 = auxv
2:	ldr r2, [r1]
	cmp r2, #0
	beq 4f
	cmp r2, #16             @ AT_HWCAP
	bne 3f
	ldr r3, [r1, #4]
	bic r3, r3, #0x8000
	str r3, [r1, #4]
3:	add r1, r1, #8
	b 2b
4:	b _start
	.section .note.GNU-stack,"",%progbits
