/* For EE payloads: code compiled for the main CPU, uploaded by your IRX. */
#ifndef IRXME_EE_H
#define IRXME_EE_H
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef signed char s8; typedef short s16; typedef int s32;

/*
 * Game code expects a 16-byte aligned stack, but the modern compiler only
 * keeps it 8-byte aligned in EABI mode. Always reach game functions through
 * these macros: they create a small thunk that realigns the stack (and
 * carries over up to eight stack arguments). Never call a game address
 * through a plain function pointer.
 *
 *   IRXME_FN(int, game_printf, 0x00541760, const char *, ...);
 *       declares game_printf() at that address
 *   IRXME_ORIG(void *, orig_open, const char *, void *, int);
 *       declares orig_open() plus a slot; the IRX passes EE_orig_open_slot
 *       to irxme_hook_native() to have it filled in
 */
#define IRXME_THUNK_(name, load) \
	__asm__(".pushsection .text\n .set push\n .set noreorder\n .set noat\n" \
	".globl " #name "\n .type " #name ", @function\n" #name ":\n" \
	" move $24, $sp\n addiu $25, $sp, -96\n li $15, -16\n and $25, $25, $15\n" \
	" move $sp, $25\n sd $31, 64($sp)\n sd $24, 72($sp)\n" \
	IRXME_CP_(0) IRXME_CP_(8) IRXME_CP_(16) IRXME_CP_(24) IRXME_CP_(32) IRXME_CP_(40) IRXME_CP_(48) IRXME_CP_(56) \
	load " jalr $25\n nop\n" \
	" ld $31, 64($sp)\n ld $24, 72($sp)\n jr $31\n move $sp, $24\n" \
	" .set pop\n .popsection\n")
#define IRXME_CP_(o) " ld $15, " #o "($24)\n sd $15, " #o "($sp)\n"
#define IRXME_FN(ret, name, addr, ...) \
	extern ret name(__VA_ARGS__); IRXME_THUNK_(name, " la $25, " #addr "\n")
#define IRXME_ORIG(ret, name, ...) \
	extern ret name(__VA_ARGS__); \
	IRXME_EXPORT volatile u32 name##_slot; \
	IRXME_THUNK_(name, " lui $25, %hi(" #name "_slot)\n lw $25, %lo(" #name "_slot)($25)\n")

#define IRXME_VAR(type, addr) (*(volatile type *)(addr))
/* Replace one word of the game when the IRX calls irxme_apply_patches().
 * addr: eight hex digits without 0x. Value may be an address:
 *   IRXME_POKE(007b92d8, u32 (*const)(void), my_function);                        */
#define IRXME_POKE(addr, type, value) \
	__typeof__(type) irxme_poke_##addr __attribute__((section(".at." #addr ",\"ax\"#"), used)) = value
/* Keep a symbol so the IRX can use it as EE_<name>. */
#define IRXME_EXPORT __attribute__((used, externally_visible))
#endif
