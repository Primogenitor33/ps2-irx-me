/* For EE payloads written in assembly. */
	.set noreorder
	.set noat
/* PATCH 0020203c   what follows replaces the game's code/data at that address
 * NEWCODE          what follows lives in the plugin's own memory (EE_BASE)   */
	.macro PATCH addr
	.section .at.\addr, "ax"
	.endm
/* FIRSTVARS: variables at exactly EE_BASE, so their addresses are plain
 * constants. Needed when lui and its partner sit in different PATCHes:
 *     myvar = EE_BASE        lui $2, HI(myvar)        lw $2, LO(myvar)($2) */
	.macro FIRSTVARS
	.section .irxmefirst, "ax"
	.endm
#define HI(a) (((a) + 0x8000) >> 16)
#define LO(a) (((a) & 0xffff) - (((a) & 0x8000) << 1))
	.macro NEWCODE
	.text
	.endm
