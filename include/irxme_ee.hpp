// For EE payloads: code compiled for the main CPU, uploaded by your IRX. Every
// .cpp in the plugin's ee/ folder is one.
#pragma once
#include <irxme/current.hpp>
using u8 = unsigned char; using u16 = unsigned short; using u32 = unsigned int; using u64 = unsigned long long;
using s8 = signed char; using s16 = short; using s32 = int; using s64 = long long;

// Not needed: without them, install() puts the code wherever there is room. They are for
// code that has to know its address when it is built. SLOT: a block (64 KB, or 16 KB in games with little
// memory) at the top of the plugin memory: 0, 1, 2... Plugins used together need
// different ones. ADDRESS: an exact one. The build looks for these two, so write plain numbers.
#define IRXME_EE_SLOT(number)
#define IRXME_EE_ADDRESS(address)

// Functions and variables that main.cpp can use as ee::<name>:
//   IRXME_EXPORT int my_function(int x) { ... }
//   IRXME_SHARED(u32, my_counter);
#define IRXME_EXPORT extern "C" __attribute__((used, externally_visible))
#define IRXME_SHARED(type, name) extern "C" { __attribute__((used, externally_visible)) volatile type name; }

// Game code expects a 16-byte aligned stack, but the modern compiler only keeps
// it 8-byte aligned in EABI mode. Always reach game functions through these
// macros: they create a small thunk that realigns the stack (and carries over up
// to eight stack arguments). Never call a game address through a function pointer.
//
//   IRXME_FUNCTION(int, game_printf, 0x00541760, const char *, ...);
//       declares game_printf() at that address
//   IRXME_ORIGINAL(void *, original_open, const char *, void *, int);
//       declares original_open() plus a slot; main.cpp passes
//       ee::original_open_slot to hook_native() to have it filled in
#define IRXME_THUNK_(name, load) \
	asm(".pushsection .text\n .set push\n .set noreorder\n .set noat\n" \
	".globl " #name "\n .type " #name ", @function\n" #name ":\n" \
	" move $24, $sp\n addiu $25, $sp, -96\n li $15, -16\n and $25, $25, $15\n" \
	" move $sp, $25\n sd $31, 64($sp)\n sd $24, 72($sp)\n" \
	IRXME_CP_(0) IRXME_CP_(8) IRXME_CP_(16) IRXME_CP_(24) IRXME_CP_(32) IRXME_CP_(40) IRXME_CP_(48) IRXME_CP_(56) \
	load " jalr $25\n nop\n" \
	" ld $31, 64($sp)\n ld $24, 72($sp)\n jr $31\n move $sp, $24\n" \
	" .set pop\n .popsection\n")
#define IRXME_CP_(o) " ld $15, " #o "($24)\n sd $15, " #o "($sp)\n"
#define IRXME_FUNCTION(ret, name, addr, ...) \
	extern "C" ret name(__VA_ARGS__); IRXME_THUNK_(name, " la $25, " #addr "\n")
#define IRXME_ORIGINAL(ret, name, ...) \
	extern "C" ret name(__VA_ARGS__); \
	IRXME_SHARED(u32, name##_slot) \
	IRXME_THUNK_(name, " lui $25, %hi(" #name "_slot)\n lw $25, %lo(" #name "_slot)($25)\n")

// A variable of the game.
#define IRXME_VARIABLE(type, addr) (*reinterpret_cast<__typeof__(type) volatile *>(addr))
// Replace one word of the game when main.cpp calls install(ee::payload).
// addr: eight hex digits without 0x. The value may be an address:
//   IRXME_REPLACE(007b92d8, u32 (*)(), my_function);
#define IRXME_REPLACE(addr, type, value) \
	extern "C" __typeof__(type) const irxme_replace_##addr; \
	__typeof__(type) const irxme_replace_##addr __attribute__((section(".at." #addr ",\"ax\"#"), used)) = value

// ---- assembly, for ported pnach files --------------------------------------------
// IRXME_CODE("...")             code or data in the plugin's own memory
// IRXME_PATCH(00123458, "...")  replaces the game's code or data at that address
// You write the delay slots.
#define IRXME_CODE(text)  asm(".text\n .set push\n .set noreorder\n .set noat\n" text "\n .set pop\n")
#define IRXME_PATCH(addr, text) \
	asm(".section .at." #addr ", \"ax\"\n .set push\n .set noreorder\n .set noat\n" text "\n .set pop\n .text\n")
// Variables at exactly the start of the payload, so their addresses are plain
// constants. Needed when lui and its partner sit in different patches. Only with
// IRXME_EE_SLOT or IRXME_EE_ADDRESS, without either it is slot 0:
//   IRXME_FIRST_VARIABLES("count = " IRXME_EE_BASE_TEXT "\n .word 0");
//   " lui $2, " HI(count) "\n lw $3, " LO(count) "($2)\n"
#define IRXME_EE_BASE_TEXT IRXME_STR(IRXME_EE_BASE)
#define IRXME_FIRST_VARIABLES(text) asm(".section .first, \"ax\"\n" text "\n .text\n")
#define HI(symbol) "(((" #symbol ") + 0x8000) >> 16)"
#define LO(symbol) "(((" #symbol ") & 0xffff) - (((" #symbol ") & 0x8000) << 1))"
