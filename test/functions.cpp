// Stand-in for a game: every function sits at its real address. In the simulator
// each one is a system call that the simulator answers. With PCSX2 defined they
// call the implementations in test/pcsx2.cpp instead.
#include <irxme/current.hpp>
#include "stand_ins.hpp"
#define IRXME_STAND_INS_(id) <id/test/stand_ins.hpp>
#define IRXME_STAND_INS(id) IRXME_STAND_INS_(id)
#include IRXME_STAND_INS(IRXME_GAME)
using irxme::game;

#ifdef PCSX2
#define BODY(name) "jal impl_" #name "\n nop\n"
#define START "jal real_main\n nop\n 1: b 1b\n nop\n"
#define ENTRY "main"
#else
#define BODY(name) "li $3, 0x4000 + %0\n syscall\n"
#define START "lui $2, 0x30\n sw $16, 0x60($2)\n jal scenario\n nop\n li $3, 0x7fff\n syscall\n"   /* 300060 proves that the entry code ran */
#define ENTRY "game_entry"
#endif
#define FUNCTION(name, address, id) \
	asm(".section .at_" #name ", \"ax\"\n .set push\n .set noreorder\n .set noat\n" \
	    "addiu $sp, $sp, -32\n sd $31, 8($sp)\n" BODY(name) "ld $31, 8($sp)\n jr $31\n addiu $sp, $sp, 32\n .set pop\n" :: "i"(id));
COMMON_STAND_INS(FUNCTION)
GAME_STAND_INS(FUNCTION)
FUNCTION(load_module, 0, 0)
#ifndef PCSX2
FUNCTION(load_file_init, 0, 6)                  // only linked if the game has no load_module
FUNCTION(call_rpc, 0, 7)
#endif

// Public sceSifLoadModule around an internal one, as Sony's library has it.
// Left out by the build when a game has only one.
asm(R"(
	.section .at_public_load_module, "ax"
	.set push
	.set noreorder
	addiu $sp, $sp, -32
	move  $8, $0
	sd    $31, 16($sp)
	jal   %0
	 move $7, $sp
	ld    $31, 16($sp)
	jr    $31
	 addiu $sp, $sp, 32
	.set pop
)" :: "i"(game.load_module_hook));

// The entry point: its first two instructions are what the pnach replaces.
asm(".section .at_entry, \"ax\"\n .set push\n .set noreorder\n .globl " ENTRY "\n" ENTRY ":\n .word %0, %1\n" START ".set pop\n"
    :: "i"(game.entry_code[0]), "i"(game.entry_code[1]));

// A function with a hook in its middle, and one that starts with a branch.
asm(R"(
	.set push
	.set noreorder
	.section .t3, "ax"
	.globl midfn
midfn:	sll   $2, $4, 1      # 320000 
	addiu $8, $0, 7      # 320004 
	addu  $2, $2, $8     # 320008 <- hooked: sees v0=10, t0=7 
	addiu $2, $2, 1      # 32000c 
	jr    $31
	 nop
branchy: beq  $4, $0, 1f     # 320018: must be refused 
	 nop
1:	jr    $31
	 nop
	.set pop
)");

// u32 kept(u32 fn, a0..): call fn with every callee-saved register holding a
// 128-bit pattern; returns 1 if all survived.
asm(R"(
	.text
	.set push
	.set noreorder
	.set noat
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
	.set pop
)");

// u32 kept_inside(): hooked at 321100, with a different 128-bit value in every
// register (lo and hi too). Returns how many came back changed.
asm(R"(
	.set push
	.set noreorder
	.set noat
	.section .t4, "ax"
	.globl kept_inside
kept_inside:
	addiu $sp, $sp, -1024
	.irp r,16,17,18,19,20,21,22,23,28,30,31
	sq    $\r, (512+\r*16)($sp)
	.endr
	li    $2, 0x12345678
	mtlo  $2
	mthi  $sp
	mtlo1 $sp
	mthi1 $2
	lui   $1, %hi(patterns)
	addiu $1, $1, %lo(patterns)
	.irp r,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	lq    $\r, (\r*16)($1)
	.endr
	b     1f
	 lq   $1, 16($1)
	.org  0x100
1:	nop                          # 321100 <- hooked
	nop
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	sq    $\r, (\r*16)($sp)
	.endr
	li    $4, 0x12345678
	mflo  $5
	mfhi1 $6
	mfhi  $7
	mflo1 $8
	xor   $5, $5, $4
	xor   $6, $6, $4
	xor   $7, $7, $sp
	xor   $8, $8, $sp
	or    $5, $5, $6
	or    $7, $7, $8
	or    $5, $5, $7
	sltu  $2, $0, $5
	lui   $1, %hi(patterns)
	addiu $1, $1, %lo(patterns)
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	ld    $3, (\r*16)($1)
	ld    $4, (\r*16)($sp)
	ld    $5, (\r*16+8)($1)
	ld    $6, (\r*16+8)($sp)
	xor   $3, $3, $4
	xor   $5, $5, $6
	or    $3, $3, $5
	sltu  $3, $0, $3
	addu  $2, $2, $3
	.endr
	.irp r,16,17,18,19,20,21,22,23,28,30,31
	lq    $\r, (512+\r*16)($sp)
	.endr
	jr    $31
	 addiu $sp, $sp, 1024
	.align 4
patterns:
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.word 0x5A000000+\r, 0x5B000000+\r, 0x5C000000+\r, 0x5D000000+\r
	.endr
	.set pop
)");
