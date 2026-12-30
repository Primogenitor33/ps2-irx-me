/*
 * Minimal IRX loader, turned into a pnach by make_pnach.py. The addresses come
 * from games/<id>/game.toml.
 *
 * 1. The entry function, normally main(), is diverted here. We remember the first two instructions of
 *    TRIGGER, a game function that runs once the IOP is ready for modules,
 *    and overwrite them with a jump to on_trigger.
 * 2. When the game first calls TRIGGER we put its instructions back, ask the
 *    IOP to load host:irxme/<id>/irxme.irx, run the EE agent that module
 *    uploads, and then start TRIGGER as if nothing happened.
 *
 * With PRELOADED (on a console, under Neutrino) the core is already there and
 * step 1 has been done by Neutrino's patches, so only on_trigger remains.
 */
#include <irxme_shared.h>

	.set noreorder
	.set noat
	.section .text
#ifndef PRELOADED
	.globl _start
_start:                             /* entered from IRXME_ENTRY, a0/a1 = argc/argv */
	addiu $sp, $sp, -32
	sd    $4, 0($sp)
	sd    $5, 8($sp)
	sd    $31, 16($sp)
	li    $8, TRIGGER
	la    $9, saved
	lw    $10, 0($8)
	lw    $11, 4($8)
	sw    $10, 0($9)
	sw    $11, 4($9)
	lw    $10, jump
	sw    $10, 0($8)
	jal   flush
	 sw   $0, 4($8)
	ld    $4, 0($sp)
	ld    $5, 8($sp)
	ld    $31, 16($sp)
	addiu $sp, $sp, 32
	.word IRXME_ENTRY_CODE0            /* the two instructions we replaced */
	j     IRXME_ENTRY + 8
	.word IRXME_ENTRY_CODE1

#endif
flush:	/* write back D-cache, invalidate I-cache */
	move  $4, $0
	li    $3, 0x64
	syscall
	li    $4, 2
	li    $3, 0x64
	syscall
	jr    $31
	 nop

on_trigger:
	addiu $sp, $sp, -80
	sd    $4, 0($sp)
	sd    $5, 8($sp)
	sd    $6, 16($sp)
	sd    $7, 24($sp)
	sd    $8, 32($sp)
	sd    $9, 40($sp)
	sd    $10, 48($sp)
	sd    $11, 56($sp)
	sd    $31, 64($sp)
	li    $8, TRIGGER
	la    $9, saved
	lw    $10, 0($9)
	lw    $11, 4($9)
	sw    $10, 0($8)
	jal   flush
	 sw   $11, 4($8)
#ifndef PRELOADED
	la    $4, path
	li    $5, IRXME_GAME_ID_SIZE       /* the core refuses to run in another game */
	la    $6, id
	jal   IRXME_LOAD_MODULE
	 nop
	bltz  $2, 1f                    /* no file, or Host Filesystem is off */
	 nop
#endif
	li    $8, 0x20000000 | IRXME_EE_CORE /* uncached view */
	lw    $9, 0($8)
	li    $10, IRXME_MAGIC
	bne   $9, $10, 1f
	 nop
	jal   flush
	 nop
	li    $8, IRXME_EE_CORE
	lw    $8, 4($8)
	jalr  $8
	 nop
1:	ld    $4, 0($sp)
	ld    $5, 8($sp)
	ld    $6, 16($sp)
	ld    $7, 24($sp)
	ld    $8, 32($sp)
	ld    $9, 40($sp)
	ld    $10, 48($sp)
	ld    $11, 56($sp)
	ld    $31, 64($sp)
	j     TRIGGER
	 addiu $sp, $sp, 80

#ifdef PRELOADED
	.globl on_trigger, saved
saved:	.word IRXME_TRIGGER_CODE0, IRXME_TRIGGER_CODE1
#else
jump:	j     on_trigger                /* data: copied over TRIGGER */
saved:	.word 0, 0
path:	.asciiz "host:irxme/" IRXME_GAME_ID "/irxme.irx"
id:	.asciiz IRXME_GAME_ID
	.balign 4
#endif
