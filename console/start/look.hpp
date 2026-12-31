// How the launcher looks: draws into a picture in main RAM and copies what changed to the TV.
//
// 640x448, interlaced: a TV shows every other line at a time, so a line of one pixel would flicker. The outer
// 5 % may be cut off. Pixels are a little taller than wide, 448 lines fill the height of 480.
#pragma once
#include <cstring>
#include <kernel.h>

namespace look {
#include "look/letters.hpp"

constexpr int W = 640, H = 448, FOOTER = 378;
constexpr float TALL = 448.f / 480;                       // height of something that should look as high as wide
constexpr u32 BLACK = 0x000000, FOOT = 0x25272B, WHITE = 0xF3F3F1, GREY = 0xA3A7AD, DARK = 0x4A4D53;      // 0xRRGGBB
constexpr u32 NEUTRAL = 0xC9CED6;                         // for what belongs to no game
inline u32 accent = NEUTRAL;                              // the colour of the game

alignas(64) inline u32 picture[H][W];                     // 0xBBGGRR, as the TV's side wants it
alignas(64) inline const u8 letters[] = {
#embed "look/letters.tga"
};
alignas(64) inline const u8 photo[] = {
#embed "look/ps2.tga"
};
constexpr int TGA_HEAD = 18, PALETTE = 256 * 3;

/* ---- to the TV --------------------------------------------------------------- */
inline bool shown;                                        // the TV shows our picture

inline volatile u64 &gs(u32 at) { return *reinterpret_cast<volatile u64 *>(0x12000000 + at); }
inline volatile u32 &io(u32 at) { return *reinterpret_cast<volatile u32 *>(0x10000000 + at); }
inline void next_picture()
{
	volatile u32 &csr = *reinterpret_cast<volatile u32 *>(0x12001000);
	csr = 8;
	while (!(csr & 8)) ;
}
inline void send(const void *data, u32 size)             // DMA channel 2, to the GIF
{
	while (io(0xA000) & 0x100) ;
	io(0xA010) = reinterpret_cast<u32>(data) & 0x1FFFFFFF;
	io(0xA020) = size / 16;
	io(0xA030) = 0;
	io(0xA000) = 0x101;
	while (io(0xA000) & 0x100) ;
}
inline void show(int x = 0, int y = 0, int w = W, int h = H)
{
	constexpr int LINES = 16;
	alignas(64) static u64 packet[12 + W * LINES / 2];
	w = (x + w + 3) & ~3; x = x < 0 ? 0 : x & ~3; w = (w > W ? W : w) - x;
	h = y + h > H ? H : y + h; y = y < 0 ? 0 : y; h -= y;
	if (w <= 0) return;
	for (int part; h > 0; y += part, h -= part) {
		part = h < LINES ? h : LINES;
		u64 *p = packet;
		*p++ = 4 | 1ull << 60;                *p++ = 0xE;       // four registers
		*p++ = 10ull << 48;                   *p++ = 0x50;      // to address 0, 640 wide, 32 bits
		*p++ = (u64)x << 32 | (u64)y << 48;   *p++ = 0x51;
		*p++ = w | (u64)part << 32;           *p++ = 0x52;
		*p++ = 0;                             *p++ = 0x53;
		*p++ = (w * part / 4) | 1 << 15 | 2ull << 58;   *p++ = 0;      // the picture itself
		for (int i = 0; i < part; i++, p += w / 2) memcpy(p, &picture[y + i][x], w * 4);
		FlushCache(0);
		send(packet, reinterpret_cast<u8 *>(p) - reinterpret_cast<u8 *>(packet));
	}
}
inline void show_all()
{
	if (shown) { show(); return; }
	io(0x3000) = 1;                                         // what the program before us left half done
	*reinterpret_cast<volatile u32 *>(0x12001000) = 0x200;
	asm volatile("sync.p");
	GsPutIMR(0xFF00);
	const bool pal = *reinterpret_cast<volatile char *>(0xBFC7FF52) == 'E';
	SetGsCrt(1, pal ? 3 : 2, 0);
	gs(0x00) = 0;                                           // nothing until the picture is there
	show();
	gs(0x70) = 10 << 9;                                     // DISPFB1: from address 0, 640 wide
	gs(0x80) = (pal ? 680 | 104 << 12 : 652 | 50 << 12) | 3 << 23 | (u64)(W * 4 - 1) << 32 | (u64)(H - 1) << 44;
	gs(0xE0) = 0;                                           // black around it
	next_picture();
	gs(0x00) = 0xFF25;
	shown = true;
}

/* ---- shapes, with soft edges --------------------------------------------------- */
constexpr u32 turned(u32 c) { return c >> 16 | (c & 0xFF00) | (c & 0xFF) << 16; }
inline void mix(int x, int y, u32 c, float much)          // c is turned already
{
	if (x < 0 || y < 0 || x >= W || y >= H || much <= 0) return;
	const u32 k = much >= 1 ? 256 : static_cast<u32>(much * 256), o = picture[y][x];
	picture[y][x] = (((c & 0xFF00FF) * k + (o & 0xFF00FF) * (256 - k)) >> 8 & 0xFF00FF) | (((c & 0xFF00) * k + (o & 0xFF00) * (256 - k)) >> 8 & 0xFF00);
}
inline float root(float v) { return __builtin_sqrtf(v); }
inline void box(int x, int y, int w, int h, u32 color, float r = 0)
{
	const u32 c = turned(color);
	for (int j = 0; j < h; j++) {
		const float v = j + .5f < r ? r - j - .5f : j + .5f > h - r ? j + .5f - h + r : 0;
		for (int i = 0; i < w; i++) {
			const float u = i + .5f < r ? r - i - .5f : i + .5f > w - r ? i + .5f - w + r : 0;
			mix(x + i, y + j, c, u > 0 && v > 0 ? r - root(u * u + v * v) + .5f : 1);
		}
	}
}
inline void disc(float cx, float cy, float r, u32 color, float opacity = 1, float hole = 0)      // looks round on the TV
{
	const u32 c = turned(color);
	for (int y = static_cast<int>(cy - r * TALL) - 1; y <= cy + r * TALL + 1; y++)
		for (int x = static_cast<int>(cx - r) - 1; x <= cx + r + 1; x++) {
			const float u = x + .5f - cx, v = (y + .5f - cy) / TALL, d = root(u * u + v * v);
			float much = r - d + .5f;
			if (hole && d - hole + .5f < much) much = d - hole + .5f;
			mix(x, y, c, (much > 1 ? 1 : much) * opacity);
		}
}
inline void line(float ax, float ay, float bx, float by, float width, u32 color)
{
	const u32 c = turned(color);
	const float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy, r = width / 2;
	for (int y = static_cast<int>((ay < by ? ay : by) - r) - 1; y <= (ay > by ? ay : by) + r + 1; y++)
		for (int x = static_cast<int>((ax < bx ? ax : bx) - r) - 1; x <= (ax > bx ? ax : bx) + r + 1; x++) {
			const float px = x + .5f - ax, py = y + .5f - ay;
			float t = (px * dx + py * dy) / l;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			const float u = px - t * dx, v = py - t * dy;
			mix(x, y, c, r - root(u * u + v * v) + .5f);
		}
}

/* ---- text ----------------------------------------------------------------------- */
inline const Letter &letter(const Font &f, char c)
{
	const u32 i = static_cast<u8>(c) - f.first;
	return f.letters[i < f.count ? i : f.count > '?' - f.first ? '?' - f.first : 0];      // names on a drive can have anything in them
}
inline int width(const Font &f, const char *s, int n = 9999)      // of the first n letters
{
	int w = 0;
	for (; *s && n--; s++) w += letter(f, *s).advance;
	return (w + 3) / 4;
}
/* y is the line the letters stand on. What doesn't fit into room ends with "...". Returns where the next one would go. */
inline int text(const Font &f, int x, int y, const char *s, u32 color, int room = W, int n = 9999)
{
	const u32 c = turned(color);
	bool cut = width(f, s, n) > room;
	const int dots = cut ? width(f, "...") : 0;
	int at = x * 4;
	for (; *s && n--; s++) {
		const Letter &l = letter(f, *s);
		if (cut && at + l.advance > (x + room - dots) * 4) { s = "..."; n = 3; cut = false; }
		const Letter &d = letter(f, *s);
		const int left = (at + 2) / 4 + d.left, top = y - f.base;
		for (int j = 0; j < f.height; j++) {
			const u8 *from = letters + TGA_HEAD + (d.y + j) * (letters[12] | letters[13] << 8) + d.x;
			for (int i = 0; i < d.width; i++) if (from[i]) mix(left + i, top + j, c, from[i] / 255.f);
		}
		at += d.advance;
	}
	return (at + 2) / 4;
}
inline void centred(const Font &f, int y, const char *s, u32 color, int x = W / 2, int room = 552)
{
	const int w = width(f, s);
	text(f, x - (w < room ? w : room) / 2, y, s, color, room);
}
/* A long text over several lines. Goes on in the next line after a space or /, or anywhere if there is none. Moves x and y on. */
inline void flow(const Font &f, int &x, int &y, const char *s, u32 color, int left = 44, int right = 596, int down = 32)
{
	while (*s) {
		int n = 0, good = 0;
		while (s[n] && x + width(f, s, n + 1) <= right) { n++; if (s[n - 1] == ' ' || s[n - 1] == '/') good = n; }
		if (!s[n]) { x = text(f, x, y, s, color); return; }
		if (good) n = good;
		else if (x > left) n = 0;                              // a whole word that may fit into a line of its own
		if (n) text(f, x, y, s, color, W, n);
		else if (x == left) return;
		s += n;
		x = left; y += down;
	}
}

/* ---- the PS2 with googly eyes --------------------------------------------------- */
enum Mood { BORED, WATCHING, WAITING, IRKED };
struct Print { short x, y, w, h; };                       // in ps2.tga
inline constexpr Print LARGE{ 0, 0, 325, 176 }, NORMAL{ 0, 176, 240, 130 }, SMALLER{ 242, 176, 186, 101 };
inline struct { const Print *print; int x, y; Mood mood; } ps2;
/* A pupil lies loose in its eye and rolls to where the mood pulls it. Both numbers go from -1 to 1. */
struct Pupil { float x, y, dx, dy, seen_x, seen_y; };
inline Pupil pupils[2] = { { 0, 1, 0, 0, 9, 9 }, { 0, 1, 0, 0, 9, 9 } };

inline void draw_ps2()
{
	const Print &p = *ps2.print;
	const u8 *colors = photo + TGA_HEAD, *pixels = colors + PALETTE;
	const int line_size = photo[12] | photo[13] << 8;
	static u32 palette[256];
	if (!palette[255]) for (int i = 0; i < 256; i++) palette[i] = colors[i * 3 + 2] | colors[i * 3 + 1] << 8 | colors[i * 3] << 16;
	for (int j = 0; j < p.h; j++) {
		const u8 *from = pixels + (p.y + j) * line_size + p.x;
		for (int i = 0; i < p.w; i++) picture[ps2.y + j][ps2.x + i] = palette[from[i]];
	}
	const float k = p.w / 1547.f;                            // places are those in the large photo
	auto at_x = [&](float x) { return ps2.x + x * k; };
	auto at_y = [&](float y) { return ps2.y + y * k * TALL; };
	auto lamp = [&](float x, float y, u32 color) { disc(at_x(x), at_y(y), 34 * k, color, .3f); disc(at_x(x), at_y(y), 17 * k, color); };
	lamp(1499, 381, ps2.mood == IRKED ? 0xFF3A2C : 0x3DFF7C);
	lamp(1493, 493, 0x4F8DFF);
	for (int i = 0; i < 2; i++) {
		const float x = i ? 945 : 640, y = i ? 530 : 600, r = i ? 150 : 138;
		disc(at_x(x + 10), at_y(y + 20), (r + 4) * k, 0x000000, .5f);
		disc(at_x(x), at_y(y), r * k, 0xB9C0C6);
		disc(at_x(x), at_y(y), r * .92f * k, 0xFBFAF5);
		disc(at_x(x + pupils[i].x * r * .34f), at_y(y + pupils[i].y * r * .34f), r * .52f * k, 0x0B0C10);
		disc(at_x(x - r * .42f), at_y(y - r * .5f), r * .15f * k, 0xFFFFFF, .85f);
		pupils[i].seen_x = pupils[i].x; pupils[i].seen_y = pupils[i].y;
	}
}
inline void place_ps2(const Print &p, int x, int y, Mood mood) { ps2 = { &p, x, y, mood }; draw_ps2(); }
inline void shake()                                       // a button was pressed
{
	static u32 dice = 1;
	for (auto &p : pupils) {
		dice = dice * 1103515245 + 12345; p.dx += ((dice >> 16 & 255) - 127.5f) / 127.5f * .16f;
		dice = dice * 1103515245 + 12345; p.dy -= .06f + (dice >> 16 & 255) / 255.f * .1f;
	}
}
/* Waits for the next picture and lets the pupils roll on. Everything that waits calls this. */
inline void tick()
{
	static constexpr float pull[4][2][2] = {                  // right, down
		{ { -.17f, .98f }, { .17f, .98f } }, { { -.99f, .14f }, { -.94f, .34f } }, { { .5f, -.87f }, { .94f, -.34f } }, { { -.82f, -.57f }, { .94f, .34f } } };
	next_picture();
	if (!shown || !ps2.print) return;
	bool moved = false;
	for (int i = 0; i < 2; i++) {
		Pupil &p = pupils[i];
		p.dx = (p.dx + pull[ps2.mood][i][0] * .012f) * .985f;
		p.dy = (p.dy + pull[ps2.mood][i][1] * .012f) * .985f;
		p.x += p.dx; p.y += p.dy;
		const float d = root(p.x * p.x + p.y * p.y);
		if (d > 1) {                                            // back from the edge
			p.x /= d; p.y /= d;
			const float out = p.dx * p.x + p.dy * p.y;
			if (out > 0) { p.dx = (p.dx - out * 1.4f * p.x) * .97f; p.dy = (p.dy - out * 1.4f * p.y) * .97f; }
		}
		const float x = p.x - p.seen_x, y = p.y - p.seen_y;
		moved = moved || x * x + y * y > .0009f;
	}
	if (!moved) return;
	draw_ps2();
	const Print &p = *ps2.print;                              // only the eyes
	show(ps2.x + p.w * 30 / 100, ps2.y + p.h * 40 / 100, p.w * 43 / 100, p.h * 46 / 100);
}

/* ---- parts of the screens ---------------------------------------------------------- */
inline void clear()
{
	memset(picture, 0, sizeof(picture));
	ps2.print = nullptr;
	box(0, FOOTER, W, H - FOOTER, FOOT);
	text(TITLE, 44, 72, "PS2", WHITE);
	text(TITLE, 119, 72, "IRX", accent);
	text(TITLE, 187, 72, "ME", WHITE);
}
enum Button { CROSS, CIRCLE, SQUARE, SIDES };
inline int button(int x, Button b, const char *what)       // in the footer. Returns where the next one goes
{
	const float cx = x + 11, cy = 410;
	disc(cx, cy, 12, 0x0A0B0D);
	if (b == CROSS) { line(cx - 5, cy - 5, cx + 5, cy + 5, 3, 0x8FB6FF); line(cx + 5, cy - 5, cx - 5, cy + 5, 3, 0x8FB6FF); }
	if (b == CIRCLE) disc(cx, cy, 7.5f, 0xFF8D86, 1, 4.5f);
	if (b == SQUARE) for (int i = 0; i < 4; i++) {
		const float s = 5.5f, u[] = { -s, s, s, -s, -s };
		line(cx + u[i], cy + u[(i + 3) % 4], cx + u[i + 1], cy + u[i], 3, 0xF3A6D8);
	}
	if (b == SIDES) for (int s = -1; s <= 1; s += 2) { line(cx + s * 3, cy - 6, cx + s * 8, cy, 3, WHITE); line(cx + s * 8, cy, cx + s * 3, cy + 6, 3, WHITE); }
	return text(TEXT, x + 30, 416, what, WHITE) + 24;
}
inline void bubble(int x, int y, const char *what)
{
	const int w = width(TEXT, what) + 34;
	box(x, y, w, 34, WHITE, 6);
	for (int i = 0; i < 13; i++) {
		const float from = x + 30 + i * .75f, to = x + 52 - i * .95f;
		for (int k = static_cast<int>(from); k <= to; k++) {
			const float a = from > k ? from - k : 0, b = to < k + 1 ? k + 1 - to : 0;
			mix(k, y + 34 + i, turned(WHITE), 1 - a - b);
		}
	}
	text(TEXT, x + 17, y + 23, what, 0x0A0B0D);
}
inline void progress(int done)                            // 0 to 10
{
	for (int i = 0; i < 10; i++) box(212 + i * 22, 406, 16, 10, i < done ? accent : DARK, 2);
	if (shown) show(212, 406, 214, 10);
}
}
