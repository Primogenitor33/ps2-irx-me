// Everything a plugin in main RAM can do. The addresses are those of scenario_sdk.cpp.
#include <irxme_ram.hpp>
#include "other.hpp"
using namespace irxme;

#define T(c) do { checks++; if (!(c)) { bad++; print("[ram] FAIL line %d\n", __LINE__); } } while (0)
static int checks, bad, frames, hits, changes;
static u32 zero[300];                                        // has to be cleared, the memory isn't
static int filled[5] = { 1, 2, 3, 4, 5 };
static const char *const words[] = { "null", "one", "two" }; // pointers in data
static int twice(int x) { return x * 2; }
static int square(int x) { return x * x; }
static int (*const functions[])(int) = { twice, square };    // and to code
static int *inside = &filled[3];
struct Big { char pad[40000]; int last; };
static Big big;                                              // variables far apart

IRXME_ORIGINAL(int, original_ta, int, int);
static int my_ta(int a, int b) { hits++; return original_ta(a + 500, b); }
IRXME_ORIGINAL(int, original_code, int);
static int my_code(int x) { return original_code(x + 2000); }

IRXME_REPLACE(00300140, int *, &filled[2]);                  // words and code in the game that point to us
IRXME_CODE(".globl ram_seven\n ram_seven: lui $2, %hi(ram_seven_value)\n jr $31\n lw $2, %lo(ram_seven_value)($2)\n .globl ram_seven_value\n ram_seven_value: .word 7");
IRXME_PATCH(00300150, "j ram_seven\n nop");
IRXME_FUNCTION(int, patched, 0x300150);

static const u32 hooked_twice[] = { 0x24850007, 0x24860009, 0x03E00008, 0 };

static int hello = 12;
IRXME_RAM_PLUGIN("ramplug")
{
	publish("ramplug.hello", &hello);                       // refused if this is loaded twice
	int sum = 0;
	for (u32 z : zero) sum |= z;
	T(sum == 0 && big.last == 0);
	T(filled[0] == 1 && filled[4] == 5 && *inside == 4);
	T(words[1][0] == 'o' && words[2][2] == 'o');
	T(functions[0](7) == 14 && functions[1](7) == 49);
	T(IRXME_VARIABLE(u32, 0x300140) == reinterpret_cast<u32>(&filled[2]) && *IRXME_VARIABLE(int *, 0x300140) == 3);
	T(patched() == 7);
	big.last = 5; T(big.last == 5);
	T(other_value(3) == 3003 && other_counter == 1);
	T(argument(0, -1) == 42 && argument(1, 9) == -7 && argument(2)[0] == 'x' && argument(3, 9) == 9 && !argument(5)[0]);
	const Pattern p[] = { { 0x12345678 }, { 0x9ABC0000, 0xFFFF0000 } };
	const u32 w[] = { 0x12345678, 0x9ABCDEF0 };
	write_code(0x300160, w);
	T(find(0x300100, 0x300200, p) == 0x300160 && find(0x300100, 0x300160, p) == 0);
	hook(0x330100, my_ta, original_ta_slot);
	write_code(0x300170, hooked_twice);
	hook(0x300170, twice);
	hook_jump(0x300170, twice);
	print("[ram] %s %d %u %x %08x %c%% %5d\n", "text", -12, 12, 0xBEEF, 0xBEEF, 'z', 34);
	print("[ram] start: %d checks, %d bad\n", checks, bad);
}
static File file;
static u8 saved[3001], loaded[3100];
static int step, wrong;
IRXME_EVERY_FRAME
{
	if (++frames == 3) {
		const int *other = published<int>("meetplug.hello");
		print("[ram] sees %d\n", other ? *other : -1);
		print("[ram] frames run\n");
	}
	if (file.busy()) return;
	switch (step++) {
	case 0:
		for (int i = 0; i < 3001; i++) saved[i] = i * 7 + (i >> 8);
		file.save("saves/ram/test.bin", saved, sizeof(saved));
		break;
	case 1:
		wrong += file.result != 3001;
		file.load("saves/ram/test.bin", loaded, sizeof(loaded));
		break;
	case 2:
		wrong += file.result != 3001;
		for (int i = 0; i < 3001; i++) wrong += loaded[i] != saved[i];
		file.load("saves/ram/test.bin", loaded, 5);
		break;
	case 3:
		wrong += file.result != 5;
		file.load("saves/not there.bin", loaded, sizeof(loaded));
		break;
	case 4:
		wrong += file.result >= 0;
		print("[ram] files: %d wrong\n", wrong);
	}
}
IRXME_CODE_CHANGE
{
	static const Pattern code[] = { { 0x24820000, 0xFFFF0000 }, { 0x24420055 }, { 0x03E00008 } };
	u32 at = find(0x314000, 0x314040, code);
	T(at == 0x314000 + 16 * result || (changes == 0 && at == 0x314000));
	if (at) hook(at, my_code, original_code_slot);
	T(find(0x300100, 0x300200, { { 0x24850007 }, { 0x24860009 }, { 0x03E00008 } }) == 0x300170);
	print("[ram] change %d: result %d, %d hits, %d bad\n", changes++, result, hits, bad);
}
