// Our code in the PS3's PS2 emulator: ps2_netemu, build 17495, in the version patched by Cobra. patch.hpp puts it there.
//
// Two calls in Cobra's code lead here: the one that reads the disc, and the one that asks for the size of the disc image. Both functions have
// to keep Cobra's r2. Nothing here may need r2 itself: no variables, no texts, everything is at a fixed address.
#include "disc.hpp"

asm(".text\n\tb .irxme_size\n\tb .irxme_read");            // at the start of the finished code, where patch.hpp expects them

using discmap::u8; using discmap::u32; using discmap::u64;

/* Calls a function at an address: one of the emulator, which all need the same r2, or one of Cobra, which has ours. Not inline assembly in
   the functions below, because then the compiler doesn't know that they call something and gives them no stack of their own. */
extern "C" long irxme_emulator(u64 a, u64 b, u64 c, u64 d, u64 address);
extern "C" long irxme_cobra(u64 a, u64 b, u64 c, u64 d, u64 address);
asm(".globl .irxme_emulator\n.irxme_emulator:\n\tmflr 0\n\tstd 0, 16(1)\n\tstdu 1, -112(1)\n\tstd 2, 40(1)\n\tlis 2, 0x75\n\tori 2, 2, 0x1280\n"
    "\tmtctr 7\n\tbctrl\n\tld 2, 40(1)\n\taddi 1, 1, 112\n\tld 0, 16(1)\n\tmtlr 0\n\tblr\n"
    ".globl .irxme_cobra\n.irxme_cobra:\n\tmflr 0\n\tstd 0, 16(1)\n\tstdu 1, -112(1)\n"
    "\tmtctr 7\n\tbctrl\n\taddi 1, 1, 112\n\tld 0, 16(1)\n\tmtlr 0\n\tblr\n"
    ".section .opd, \"aw\"\n.balign 8\n.globl irxme_emulator, irxme_cobra\n"
    "irxme_emulator: .quad .irxme_emulator, .TOC.@tocbase, 0\nirxme_cobra: .quad .irxme_cobra, .TOC.@tocbase, 0\n"
    ".type .irxme_emulator, @function\n.type .irxme_cobra, @function\n.text");
template <u32 ADDRESS> static inline long emulator(u64 a, u64 b = 0, u64 c = 0, u64 d = 0) { return irxme_emulator(a, b, c, d, ADDRESS); }
template <u32 ADDRESS> static inline long cobra(u64 a, u64 b = 0, u64 c = 0, u64 d = 0) { return irxme_cobra(a, b, c, d, ADDRESS); }

struct Emulator {
	int open(const char *path) { return static_cast<int>(emulator<0x1ECC5C>(0, reinterpret_cast<u64>(path))); }
	void close(int f) { emulator<0x1ECB10>(static_cast<u64>(f)); }
	int read(int f, u64 at, u8 *to, int size) { return static_cast<int>(emulator<0x1ED5CC>(static_cast<u64>(f), at, reinterpret_cast<u64>(to), static_cast<u64>(size))); }
	int image(int f, u64 at, u8 *to, int size) { return static_cast<int>(cobra<0x3BDC>(static_cast<u64>(f), at, reinterpret_cast<u64>(to), static_cast<u64>(size))); }
};
/* Cobra's variables: +4 the disc image's path, empty if the game isn't one, +2056 the made-up first sector was read, +2064 the size. */
static volatile u8 *const game = reinterpret_cast<volatile u8 *>(0x3174478);
static discmap::State &state = *reinterpret_cast<discmap::State *>(0x3175480);      // patch.hpp makes the emulator clear it

struct Host : Emulator {
	int open_map()                                          // a text would need r2
	{
		volatile u64 name[2];
		name[0] = 0x6972786D652F6469; name[1] = 0x73632E6D61700000;      // discmap::MAP
		return open(const_cast<const char *>(reinterpret_cast<volatile char *>(name)));
	}
};

/* In place of Cobra's function at 0x3FF8. about: what fstat fills in, the size is at +40. */
extern "C" __attribute__((section(".text.size"), used)) long irxme_size(u64 fd, u8 *about)
{
	const long result = cobra<0x3FF8>(fd, reinterpret_cast<u64>(about));
	if (static_cast<int>(result) < 0 || !game[4]) return result;
	Host host;
	volatile u64 *const size = reinterpret_cast<volatile u64 *>(0x3174478 + 2064);
	const u64 with_mods = discmap::Disc<Host>{ state, host }.start(static_cast<int>(fd), *size);
	*size = with_mods;
	*reinterpret_cast<volatile u64 *>(about + 40) = with_mods;
	return result;
}
/* In place of Cobra's function at 0x3BDC. */
extern "C" __attribute__((section(".text.read"), used)) long irxme_read(u64 fd, u64 at, u8 *to, u64 size)
{
	if (!game[4] || !*reinterpret_cast<volatile u32 *>(0x3174478 + 2056)) return cobra<0x3BDC>(fd, at, reinterpret_cast<u64>(to), size);
	Host host;
	return discmap::Disc<Host>{ state, host }.read(static_cast<int>(fd), at, to, static_cast<int>(size));
}
