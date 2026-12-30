/* Same layout as test/game.S, but each function runs a real implementation. */
#include <irxme_game.h>
	.set noreorder
	.set noat
	.macro FN name, addr, id
	.section .g\name, "ax"
g_\name:	addiu $sp, $sp, -32
	sd    $31, 8($sp)
	jal   impl_\name
	 nop
	ld    $31, 8($sp)
	jr    $31
	 addiu $sp, $sp, 32
	.endm
#define X(n,a,i) FN n, a, i
#include "common_fns.h"
#include "fns.h"
	FN load_module, IRXME_LOAD_MODULE_HOOK, 0
#if IRXME_LOAD_MODULE_HOOK != IRXME_LOAD_MODULE
	.section .gpublic, "ax"
	addiu $sp, $sp, -32
	move  $8, $0
	sd    $31, 16($sp)
	jal   IRXME_LOAD_MODULE_HOOK
	 move $7, $sp
	ld    $31, 16($sp)
	jr    $31
	 addiu $sp, $sp, 32
#endif
	.section .gentry, "ax"
	.globl main
main:	.word IRXME_ENTRY_CODE0
	.word IRXME_ENTRY_CODE1
	jal   real_main
	 nop
1:	b 1b
	 nop
