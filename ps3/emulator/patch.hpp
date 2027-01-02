// Puts our code into a decrypted ps2_netemu. Only into build 17495 as patched by Cobra: each place is checked first.
#pragma once
#include <vector>
#include "disc.hpp"

namespace discmap {
constexpr u32 CODE = 0x47D0, CODE_END = 0x7FF0;           // Cobra's part of the program ends before, the emulator goes on after it
constexpr u32 STATE = 0x3175480, STATE_END = STATE + 0x4000;
static_assert(sizeof(State) <= STATE_END - STATE);

/* The program as an ELF file. Returns what is wrong, or nullptr. Nothing is changed then. */
inline const char *patch(std::vector<u8> &elf, const std::vector<u8> &code)
{
	constexpr u32 FILE_AT = 0x10000, LAST_PART = 64 + 2 * 56;     // where address 0 is in the file, and the header of the last part
	constexpr u32 DATA = 0x821000;
	auto put = [&](u32 at, u32 v) { for (int i = 0; i < 4; i++) elf[at + i] = static_cast<u8>(v >> (24 - 8 * i)); };
	auto call = [](u32 from, u32 to) { return 0x48000001 | ((to - from) & 0x3FFFFFC); };
	struct Place { u32 address, before, after; };
	const Place places[] = {
		{ 0x39E8, call(0x39E8, 0x3FF8), call(0x39E8, CODE) },       // the size of the disc image
		{ 0x3B88, call(0x3B88, 0x3BDC), call(0x3B88, CODE + 4) },   // reading the disc
		{ 0x0154, 0x3C600317, 0x3C600317 },                         // the start clears the memory up to here,
		{ 0x0158, 0x60635480, 0x60630000 | (STATE_END & 0xFFFF) },  // now with our State
	};
	if (elf.size() < 0x6F1000 + 0x2FFA00 || big(elf.data()) != 0x7F454C46 || big64(&elf[LAST_PART + 8]) != 0x6F1000 || big64(&elf[LAST_PART + 16]) != DATA) return "Not the program of ps2_netemu";
	if (code.size() > CODE_END - CODE) return "Our code is too large";
	for (auto &p : places) if (big(&elf[FILE_AT + p.address]) != p.before) return "Another version of ps2_netemu";
	if (big64(&elf[LAST_PART + 40]) != STATE - 8 - DATA) return "Another version of ps2_netemu";
	for (u32 i = CODE; i < CODE_END; i++) if (elf[FILE_AT + i]) return "The place for our code isn't empty";
	for (auto &p : places) put(FILE_AT + p.address, p.after);
	for (u32 i = 0; i < code.size(); i++) elf[FILE_AT + CODE + i] = code[i];
	put(LAST_PART + 44, STATE_END - DATA);                       // the part is that much longer in memory. The launcher knows ours by it
	return nullptr;
}
}
