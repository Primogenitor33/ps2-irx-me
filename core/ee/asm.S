#include "frame.h"
	.set noreorder
	.set noat
	.text

/* Previous Status goes to $4; clobbers $2. */
	.macro IRQ_OFF
	mfc0  $4, $12
91:	di
	sync.p
	mfc0  $2, $12
	srl   $2, $2, 16
	andi  $2, $2, 1
	bnez  $2, 91b
	 nop
	.endm
	.macro IRQ_RESTORE
	srl   $2, $4, 16
	andi  $2, $2, 1
	beqz  $2, 92f
	 nop
	ei
92:
	.endm

/* Reached from a generated hook stub:
 *   sp already lowered by ENTRY, original $at at 0(sp), $at = descriptor.
 *
 * Game threads can have small stacks and several hooks may sit on one
 * function, so nothing of ours stays on the game's stack: we take a slot,
 * save the complete user register set there and run on the slot's own stack.
 * The same path serves function hooks and mid-function hooks. */
	.globl irxme_hook_common
irxme_hook_common:
	sq    $2, 16($sp)
	sq    $3, 32($sp)
	sq    $4, 48($sp)
	IRQ_OFF
	lui   $2, %hi(irxme_free_slot)
	lw    $3, %lo(irxme_free_slot)($2)
	beqz  $3, 1f
	 nop
	lw    $2, 0($3)
	sq    $5, 64($sp)
	lui   $5, %hi(irxme_free_slot)
	sw    $2, %lo(irxme_free_slot)($5)
	lq    $5, 64($sp)
1:	IRQ_RESTORE
	bnez  $3, 2f
	 nop
	/* every slot in use: run the original as if not hooked */
	lui   $3, %hi(irxme_slot_misses)
	lw    $2, %lo(irxme_slot_misses)($3)
	addiu $2, $2, 1
	sw    $2, %lo(irxme_slot_misses)($3)
	lq    $2, 16($sp)
	lq    $3, 32($sp)
	lq    $4, 48($sp)
	lw    $1, DESC_PASS($1)
	jr    $1
	 nop

2:	addiu $3, $3, SLOT_STACK        /* $3 = frame */
	.irp r,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	sq    $\r, (\r*16)($3)
	.endr
	lq    $2, 0($sp)
	sq    $2, (1*16)($3)
	lq    $2, 16($sp)
	sq    $2, (2*16)($3)
	lq    $2, 32($sp)
	sq    $2, (3*16)($3)
	lq    $2, 48($sp)
	sq    $2, (4*16)($3)
	sw    $1, FR_DESC($3)
	addiu $2, $sp, ENTRY
	sd    $2, (29*16)($3)
	move  $sp, $3
	mflo  $2
	mfhi  $3
	sd    $2, FR_HILO($sp)
	sd    $3, (FR_HILO+8)($sp)
	mflo1 $2
	mfhi1 $3
	sd    $2, (FR_HILO+16)($sp)
	sd    $3, (FR_HILO+24)($sp)
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	swc1  $f\r, (FR_FPR+\r*4)($sp)
	.endr
	cfc1  $2, $31
	sw    $2, FR_FCR31($sp)
	sw    $0, FR_SKIP($sp)
	sw    $0, FR_COOKIE($sp)
	sw    $0, FR_USED($sp)
	jal   irxme_hook_dispatch
	 move $4, $sp

	lw    $2, FR_FCR31($sp)
	ctc1  $2, $31
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	lwc1  $f\r, (FR_FPR+\r*4)($sp)
	.endr
	ld    $2, FR_HILO($sp)
	ld    $3, (FR_HILO+8)($sp)
	mtlo  $2
	mthi  $3
	ld    $2, (FR_HILO+16)($sp)
	ld    $3, (FR_HILO+24)($sp)
	mtlo1 $2
	mthi1 $3
	.irp r,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	lq    $\r, (\r*16)($sp)
	.endr
	/* back to the game's stack, then give the slot back */
	move  $3, $sp
	lw    $2, (29*16)($3)
	addiu $sp, $2, -ENTRY
	lq    $2, (1*16)($3)
	sq    $2, 0($sp)
	lq    $2, (2*16)($3)
	sq    $2, 16($sp)
	lq    $2, (3*16)($3)
	sq    $2, 32($sp)
	lq    $2, (4*16)($3)
	sq    $2, 48($sp)
	lw    $1, FR_DESC($3)
	lw    $1, DESC_TAIL($1)
	addiu $3, $3, -SLOT_STACK
	IRQ_OFF
	sq    $5, 64($sp)
	lui   $5, %hi(irxme_free_slot)
	lw    $2, %lo(irxme_free_slot)($5)
	sw    $2, 0($3)
	sw    $3, %lo(irxme_free_slot)($5)
	lq    $5, 64($sp)
	IRQ_RESTORE
	lq    $2, 16($sp)
	lq    $3, 32($sp)
	lq    $4, 48($sp)
	jr    $1                        /* tail restores $at and sp */
	 nop

/* void irxme_call_frame(Frame *f, u32 func)
 * Runs func with the frame's argument registers on the game's own stack, at
 * the caller's sp: stack arguments are in place and func has exactly the
 * room it would have without the hook. Results go back into the frame. */
	.globl irxme_call_frame
irxme_call_frame:
	addiu $sp, $sp, -16
	sd    $31, 0($sp)
	sd    $16, 8($sp)
	move  $16, $4
	move  $25, $5
	sw    $sp, FR_SAVESP($16)
	.irp r,2,3,4,5,6,7,8,9,10,11,12,13,14,15,24
	lq    $\r, (\r*16)($16)
	.endr
	.irp r,12,13,14,15,16,17,18,19
	lwc1  $f\r, (FR_FPR+\r*4)($16)
	.endr
	lw    $sp, (29*16)($16)
	jalr  $25
	 nop
	sq    $2, (2*16)($16)
	sq    $3, (3*16)($16)
	swc1  $f0, FR_FPR($16)
	swc1  $f1, (FR_FPR+4)($16)
	lw    $sp, FR_SAVESP($16)
	ld    $31, 0($sp)
	ld    $16, 8($sp)
	jr    $31
	 addiu $sp, $sp, 16

/* void irxme_call_regs(const u32 *in, u32 *out, u32 stack)
 * in: func, 8 ints, 8 floats, 8 stack words. out: v0, v1, f0.
 * stack: run func there, or 0 to stay on the current stack. */
	.globl irxme_call_regs
irxme_call_regs:
	addiu $sp, $sp, -32
	sd    $31, 0($sp)
	sd    $16, 8($sp)
	sd    $17, 16($sp)
	move  $16, $5
	move  $17, $sp
	bnez  $6, 1f
	 move $2, $4
	move  $6, $sp
1:	addiu $6, $6, -64
	li    $3, -16
	and   $sp, $6, $3
	.irp n,0,1,2,3,4,5,6,7
	lw    $3, ((17+\n)*4)($2)
	sd    $3, (\n*8)($sp)
	.endr
	lwc1  $f12, (9*4)($2)
	lwc1  $f13, (10*4)($2)
	lwc1  $f14, (11*4)($2)
	lwc1  $f15, (12*4)($2)
	lwc1  $f16, (13*4)($2)
	lwc1  $f17, (14*4)($2)
	lwc1  $f18, (15*4)($2)
	lwc1  $f19, (16*4)($2)
	lw    $25, 0($2)
	.irp n,4,5,6,7,8,9,10,11
	lw    $\n, ((\n-3)*4)($2)
	.endr
	jalr  $25
	 nop
	sw    $2, 0($16)
	sw    $3, 4($16)
	swc1  $f0, 8($16)
	move  $sp, $17
	ld    $31, 0($sp)
	ld    $16, 8($sp)
	ld    $17, 16($sp)
	jr    $31
	 addiu $sp, $sp, 32

	.macro KCALL name, num
	.globl \name
\name:	li    $3, \num
	syscall
	jr    $31
	 nop
	.endm
	KCALL k_AddIntcHandler, 0x10
	KCALL k_EnableIntc, 0x14
	KCALL k_CreateThread, 0x20
	KCALL k_StartThread, 0x22
	KCALL k_CreateSema, 0x40
	KCALL k_iSignalSema, -0x43
	KCALL k_WaitSema, 0x44
	KCALL k_FlushCache, 0x64

	.globl irxme_get_gp
irxme_get_gp:
	jr    $31
	 move $2, $28
