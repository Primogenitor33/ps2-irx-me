// How the PS3 launcher looks: draws into a picture of 1280x720 in memory, which main.cpp puts on the TV.
// The same style as the launcher for the PS2 (console/start/look.hpp), for a picture with square pixels.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

extern "C" const std::uint8_t letters_raw[], ps2_raw[];   // 256 greys; 256 colours with the palette first

namespace look {
#include "look/letters.hpp"
using u8 = std::uint8_t; using u32 = std::uint32_t;
constexpr int W = 1280, H = 720, FOOTER = 620, LEFT = 90;  // the outer 5 % may be cut off
constexpr u32 BLACK = 0x000000, FOOT = 0x25272B, WHITE = 0xF3F3F1, GREY = 0xA3A7AD, DARK = 0x4A4D53, GOOD = 0x3DDC74, BAD = 0xFF5A4A;
inline u32 accent = 0x38BDF0;
inline u32 picture[H][W];                                 // 0x00RRGGBB

inline void mix(int x, int y, u32 c, float much)
{
	if (x < 0 || y < 0 || x >= W || y >= H || much <= 0) return;
	const u32 k = much >= 1 ? 256 : static_cast<u32>(much * 256), o = picture[y][x];
	picture[y][x] = (((c & 0xFF00FF) * k + (o & 0xFF00FF) * (256 - k)) >> 8 & 0xFF00FF) | (((c & 0xFF00) * k + (o & 0xFF00) * (256 - k)) >> 8 & 0xFF00);
}
inline void box(int x, int y, int w, int h, u32 c, float r = 0)
{
	for (int j = 0; j < h; j++) {
		const float v = j + .5f < r ? r - j - .5f : j + .5f > h - r ? j + .5f - h + r : 0;
		for (int i = 0; i < w; i++) {
			const float u = i + .5f < r ? r - i - .5f : i + .5f > w - r ? i + .5f - w + r : 0;
			mix(x + i, y + j, c, u > 0 && v > 0 ? r - std::sqrt(u * u + v * v) + .5f : 1);
		}
	}
}
inline void disc(float cx, float cy, float r, u32 c, float opacity = 1, float hole = 0)
{
	for (int y = static_cast<int>(cy - r) - 1; y <= cy + r + 1; y++)
		for (int x = static_cast<int>(cx - r) - 1; x <= cx + r + 1; x++) {
			const float u = x + .5f - cx, v = y + .5f - cy, d = std::sqrt(u * u + v * v);
			const float much = std::min<float>(r - d + .5f, hole ? d - hole + .5f : 1);
			mix(x, y, c, std::min<float>(much, 1.f) * opacity);
		}
}
inline void line(float ax, float ay, float bx, float by, float width, u32 c)
{
	const float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy, r = width / 2;
	for (int y = static_cast<int>(std::min<float>(ay, by) - r) - 1; y <= std::max<float>(ay, by) + r + 1; y++)
		for (int x = static_cast<int>(std::min<float>(ax, bx) - r) - 1; x <= std::max<float>(ax, bx) + r + 1; x++) {
			const float px = x + .5f - ax, py = y + .5f - ay, t = std::min<float>(std::max<float>((px * dx + py * dy) / l, 0.f), 1.f);
			const float u = px - t * dx, v = py - t * dy;
			mix(x, y, c, r - std::sqrt(u * u + v * v) + .5f);
		}
}

inline const Letter &letter(const Font &f, char c) { const u32 i = static_cast<u8>(c) - 32u; return f.letters[i < 95 ? i : '?' - 32]; }
inline int width(const Font &f, const char *s) { int w = 0; for (; *s; s++) w += letter(f, *s).advance; return (w + 3) / 4; }
/* y is the line the letters stand on. What doesn't fit into room ends with "...". */
inline int text(const Font &f, int x, int y, const char *s, u32 c, int room = W)
{
	bool cut = width(f, s) > room;
	const int dots = cut ? width(f, "...") : 0;
	int at = x * 4;
	for (; *s; s++) {
		if (cut && at + letter(f, *s).advance > (x + room - dots) * 4) { s = "..."; cut = false; }
		const Letter &l = letter(f, *s);
		for (int j = 0; j < f.height; j++) {
			const u8 *from = letters_raw + (l.y + j) * LETTERS_WIDTH + l.x;
			for (int i = 0; i < l.width; i++) if (from[i]) mix((at + 2) / 4 + l.left + i, y - f.base + j, c, from[i] / 255.f);
		}
		at += l.advance;
	}
	return (at + 2) / 4;
}

/* ---- the PS2 with googly eyes ---- */
enum Mood { BORED, WAITING, IRKED };
struct Pupil { float x = 0, y = 1, dx = 0, dy = 0; };
inline Pupil pupils[2];
inline void roll(Mood mood)                               // once per picture. They lie loose in their eyes
{
	static constexpr float pull[3][2][2] = { { { -.17f, .98f }, { .17f, .98f } }, { { .5f, -.87f }, { .94f, -.34f } }, { { -.82f, -.57f }, { .94f, .34f } } };
	for (int i = 0; i < 2; i++) {
		Pupil &p = pupils[i];
		p.dx = (p.dx + pull[mood][i][0] * .012f) * .985f; p.dy = (p.dy + pull[mood][i][1] * .012f) * .985f;
		p.x += p.dx; p.y += p.dy;
		const float d = std::sqrt(p.x * p.x + p.y * p.y);
		if (d <= 1) continue;
		p.x /= d; p.y /= d;
		const float out = p.dx * p.x + p.dy * p.y;
		if (out > 0) { p.dx = (p.dx - out * 1.4f * p.x) * .97f; p.dy = (p.dy - out * 1.4f * p.y) * .97f; }
	}
}
inline void shake()                                       // a button was pressed
{
	static u32 dice = 1;
	for (auto &p : pupils) {
		dice = dice * 1103515245 + 12345; p.dx += ((dice >> 16 & 255) - 127.5f) / 127.5f * .16f;
		dice = dice * 1103515245 + 12345; p.dy -= .06f + (dice >> 16 & 255) / 255.f * .1f;
	}
}
inline void ps2(int x0, int y0, Mood mood)
{
	for (int j = 0; j < PHOTO_HEIGHT; j++) for (int i = 0; i < PHOTO_WIDTH; i++) {
		const u8 *c = ps2_raw + ps2_raw[768 + j * PHOTO_WIDTH + i] * 3;
		picture[y0 + j][x0 + i] = u32{c[0]} << 16 | u32{c[1]} << 8 | c[2];
	}
	const float k = PHOTO_WIDTH / 1547.f;                    // places are those in the large photo
	auto lamp = [&](float x, float y, u32 c) { disc(x0 + x * k, y0 + y * k, 34 * k, c, .3f); disc(x0 + x * k, y0 + y * k, 17 * k, c); };
	lamp(1499, 381, mood == IRKED ? 0xFF3A2C : 0x3DFF7C);
	lamp(1493, 493, 0x4F8DFF);
	for (int i = 0; i < 2; i++) {
		const float x = x0 + (i ? 945 : 640) * k, y = y0 + (i ? 530 : 600) * k, r = (i ? 150 : 138) * k;
		disc(x + 10 * k, y + 20 * k, r + 4 * k, 0, .5f);
		disc(x, y, r, 0xB9C0C6); disc(x, y, r * .92f, 0xFBFAF5);
		disc(x + pupils[i].x * r * .34f, y + pupils[i].y * r * .34f, r * .52f, 0x0B0C10);
		disc(x - r * .42f, y - r * .5f, r * .15f, 0xFFFFFF, .85f);
	}
}

/* ---- parts of the screens ---- */
enum Button { CROSS, CIRCLE, SQUARE, TRIANGLE };
inline int button(int x, Button b, const char *what)       // in the footer. Returns where the next one goes
{
	const float cx = x + 18, cy = 670, s = 9;
	disc(cx, cy, 20, 0x0A0B0D);
	if (b == CROSS) { line(cx - s, cy - s, cx + s, cy + s, 4, 0x8FB6FF); line(cx + s, cy - s, cx - s, cy + s, 4, 0x8FB6FF); }
	if (b == CIRCLE) disc(cx, cy, 12, 0xFF8D86, 1, 8);
	if (b == SQUARE) for (int i = 0; i < 4; i++) { const float u[] = { -s, s, s, -s, -s }; line(cx + u[i], cy + u[(i + 3) % 4], cx + u[i + 1], cy + u[i], 4, 0xF3A6D8); }
	if (b == TRIANGLE) { line(cx, cy - 11, cx - 10, cy + 7, 4, 0x8FE0C0); line(cx - 10, cy + 7, cx + 10, cy + 7, 4, 0x8FE0C0); line(cx + 10, cy + 7, cx, cy - 11, 4, 0x8FE0C0); }
	return text(TEXT, x + 48, 680, what, WHITE) + 40;
}
inline void frame()
{
	std::memset(picture, 0, sizeof(picture));
	box(0, FOOTER, W, H - FOOTER, FOOT);
	int x = text(TITLE, LEFT, 110, "PS2", WHITE);
	x = text(TITLE, x + 6, 110, "IRX", accent);
	text(TITLE, x + 6, 110, "ME", WHITE);
}
inline void bubble(int x, int y, const char *what)
{
	const int w = width(TEXT, what) + 48;
	box(x, y, w, 54, WHITE, 9);
	for (int i = 0; i < 20; i++) for (int k = 0; k <= 32 - i * 1.6f; k++) mix(x + 50 + k + i / 2, y + 54 + i, WHITE, 1);
	text(TEXT, x + 24, y + 37, what, 0x0A0B0D);
}
}
