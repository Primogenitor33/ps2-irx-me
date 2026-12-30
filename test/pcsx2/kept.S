	.set noreorder
	.set noat
	.text
/* u32 kept(u32 fn, a0..): call fn with every callee-saved register holding a
 * 128-bit pattern; returns 1 if all survived, bits otherwise. */
	.globl kept
kept:
	addiu $sp, $sp, -192
	sd    $31, 0($sp)
	.irp r,16,17,18,19,20,21,22,23
	sq    $\r, ((\r-15)*16)($sp)
	.endr
	sq    $30, 144($sp)
	addiu $2, $sp, -16
	.irp r,16,17,18,19,20,21,22,23,30
	li    $3, 0x11110000 + \r
	sd    $3, 0($2)
	dsll32 $3, $3, 0
	sd    $3, 8($2)
	lq    $\r, 0($2)
	.endr
	move  $25, $4
	move  $4, $5
	move  $5, $6
	jalr  $25
	 move $6, $7
	li    $8, 1
	addiu $2, $sp, -16
	.irp r,16,17,18,19,20,21,22,23,30
	sq    $\r, 0($2)
	li    $3, 0x11110000 + \r
	ld    $9, 0($2)
	bne   $9, $3, 1f
	 dsll32 $3, $3, 0
	ld    $9, 8($2)
	beq   $9, $3, 2f
	 nop
1:	li    $8, 0
2:
	.endr
	.irp r,16,17,18,19,20,21,22,23
	lq    $\r, ((\r-15)*16)($sp)
	.endr
	lq    $30, 144($sp)
	ld    $31, 0($sp)
	move  $2, $8
	jr    $31
	 addiu $sp, $sp, 192
