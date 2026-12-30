	.set noreorder
	.section .t3, "ax"
	.globl midfn
midfn:	sll   $2, $4, 1      /* 320000 */
	addiu $8, $0, 7      /* 320004 */
	addu  $2, $2, $8     /* 320008 <- hooked: sees v0=10, t0=7 */
	addiu $2, $2, 1      /* 32000c */
	jr    $31
	 nop
branchy: beq  $4, $0, 1f     /* 320018: must be refused */
	 nop
1:	jr    $31
	 nop
