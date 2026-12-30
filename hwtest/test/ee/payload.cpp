// The EE half of the hardware test: a text screen drawn without the game's help,
// and small functions for the plugin to call and hook.
#include <irxme_ee.hpp>

IRXME_EE_SLOT(8)   // away from the plugins it is tested with

IRXME_ORIGINAL(int, original_native, int);
IRXME_EXPORT __attribute__((noinline)) int plain(int a, float b) { return a * 3 + static_cast<int>(b * 2.0f); }
IRXME_EXPORT __attribute__((noinline)) int redirected(int a) { return a + 1000; }
IRXME_EXPORT int replacement(int a) { return original_native(a * 2) + 1; }
IRXME_EXPORT int call_plain(int a) { return plain(a, 2.5f); }
IRXME_EXPORT int call_redirected(int a) { return redirected(a); }

// ---- screen ----------------------------------------------------------------------
constexpr int W = 640, H = 448, CELL_W = 12, CELL_H = 18;
IRXME_SHARED(u32, screen_error);
alignas(64) static u64 packet[2 * (12 + CELL_W * CELL_H / 4)];

// 5x7 letters, one byte per column, bit 0 at the top; from space to '_'.
static const u8 font[64][5] = {
	{0,0,0,0,0},{0,0,0x5F,0,0},{0,7,0,7,0},{0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,8,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0,5,3,0,0},
	{0,0x1C,0x22,0x41,0},{0,0x41,0x22,0x1C,0},{0x14,8,0x3E,8,0x14},{8,8,0x3E,8,8},{0,0x50,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},
	{0x3E,0x51,0x49,0x45,0x3E},{0,0x42,0x7F,0x40,0},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{1,0x71,9,5,3},
	{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1E},{0,0x36,0x36,0,0},{0,0x56,0x36,0,0},{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
	{0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,9,9,9,1},{0x3E,0x41,0x49,0x49,0x7A},
	{0x7F,8,8,8,0x7F},{0,0x41,0x7F,0x41,0},{0x20,0x40,0x41,0x3F,1},{0x7F,8,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,2,0xC,2,0x7F},{0x7F,4,8,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
	{0x7F,9,9,9,6},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,9,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{1,1,0x7F,1,1},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
	{0x63,0x14,8,0x14,0x63},{7,8,0x70,8,7},{0x61,0x51,0x49,0x45,0x43},{0,0x7F,0x41,0x41,0},{2,4,8,0x10,0x20},{0,0x41,0x41,0x7F,0},{4,2,1,2,4},{0x40,0x40,0x40,0x40,0x40},
};

static volatile u64 &gs(u32 a) { return *reinterpret_cast<volatile u64 *>(0x12000000 + a); }
static volatile u32 &reg(u32 a) { return *reinterpret_cast<volatile u32 *>(0x10000000 + a); }
static u64 *uncached() { return reinterpret_cast<u64 *>(reinterpret_cast<u32>(packet) | 0x20000000); }
static u64 tag(u32 count, bool last, int format) { return count | u64(last) << 15 | u64(format) << 58 | 1ull << 60; }

static void send(u32 quads)
{
	reg(0xE010) = 4;                              // D_STAT: forget an old end of channel 2
	reg(0xA010) = reinterpret_cast<u32>(packet);  // D2_MADR
	reg(0xA020) = quads;                          // D2_QWC
	asm volatile("sync.l; sync.p");
	reg(0xA000) = 0x101;                          // D2_CHCR: from memory, go
	for (u32 i = 0; reg(0xA000) & 0x100; i++) if (i > 20000000) { screen_error = 1; return; }
}
static void set_crt(int interlaced, int mode, int frames)
{
	register int a asm("$4") = interlaced; register int b asm("$5") = mode; register int c asm("$6") = frames; register int n asm("$3") = 2;
	asm volatile("syscall" : "+r"(n), "+r"(a), "+r"(b), "+r"(c) :: "$2", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "$31", "memory");
}

IRXME_EXPORT int screen_start(u32 background)
{
	reg(0x3000) = 1;                              // GIF reset
	gs(0x1000) = 0x200;                           // GS reset
	asm volatile("sync.l; sync.p");
	for (int i = 0; i < 2000; i++) asm volatile("nop");
	set_crt(1, 2, 0);                             // interlaced, NTSC, field
	if (!(reg(0xE000) & 1)) reg(0xE000) = 1;      // D_CTRL: DMA on
	gs(0x0000) = 0xFFA5;                          // PMODE: circuit 1, opaque
	gs(0x0070) = (W / 64) << 9;                   // DISPFB1: address 0, 32 bit
	gs(0x0080) = u64(636) | u64(50) << 12 | u64(3) << 23 | u64(W * 4 - 1) << 32 | u64(H - 1) << 44;
	gs(0x00E0) = 0;                               // BGCOLOR
	u64 *p = uncached();
	auto put = [&](u64 value, u64 where) { *p++ = value; *p++ = where; };
	put(tag(10, true, 0), 0xE);                   // ten register writes
	put(u64(W / 64) << 16, 0x4C);                 // FRAME_1
	put(0, 0x18);                                 // XYOFFSET_1
	put(u64(W - 1) << 16 | u64(H - 1) << 48, 0x40);  // SCISSOR_1
	put(0x30000, 0x47);                           // TEST_1: always
	put(1ull << 32 | 0xE0, 0x4E);                 // ZBUF_1: don't write
	put(1, 0x1A);                                 // PRMODECONT
	put(6, 0x00);                                 // PRIM: sprite
	put(background | 0x80000000u, 0x01);          // RGBAQ
	put(0, 0x05);                                 // XYZ2, twice
	put(u64(W * 16) | u64(H * 16) << 16, 0x05);
	send(11);
	return screen_error;
}

static void letter(int x, int y, int c, u32 ink, u32 paper)
{
	if (c >= 'a' && c <= 'z') c -= 32;
	if (c < 32 || c > 95) c = '?';
	u64 *p = uncached();
	*p++ = tag(4, false, 0); *p++ = 0xE;
	*p++ = u64(W / 64) << 48; *p++ = 0x50;        // BITBLTBUF: to address 0
	*p++ = u64(x) << 32 | u64(y) << 48; *p++ = 0x51;
	*p++ = CELL_W | u64(CELL_H) << 32; *p++ = 0x52;
	*p++ = 0; *p++ = 0x53;
	constexpr u32 quads = CELL_W * CELL_H / 4;
	*p++ = tag(quads, true, 2); *p++ = 0;
	u32 *d = reinterpret_cast<u32 *>(p);
	for (int j = 0; j < CELL_H; j++)
		for (int i = 0; i < CELL_W; i++) {
			int column = i / 2, row = (j - 2) / 2;
			bool on = i < 10 && j >= 2 && row < 7 && font[c - 32][column] >> row & 1;
			*d++ = (on ? ink : paper) | 0x80000000;
		}
	send(6 + quads);
}
IRXME_EXPORT int screen_text(int x, int y, const char *s, u32 ink, u32 paper)
{
	for (; *s && x + CELL_W <= W; s++, x += CELL_W) letter(x, y, *s, ink, paper);
	return screen_error;
}
