/*
 * discfs.irx - makes the folder mods/<game> on the game's own disc readable as "host:", for the PS2 emulator
 * of a PS3, which has neither host: nor Neutrino. The loader in the game's program loads it from the disc.
 *
 * The game's disc driver does the reading. The folder is read once and kept as a list of name hashes, like in
 * irxmefs. Mods can save something if the patch for the PS3's emulator is there (ps3/emulator/save.hpp): it writes
 * into overlay.vfs on the PS3's hard drive, which is laid over the folder like in irxmefs.
 */
#define IRXME_ANY_GAME
#include <irxme.hpp>
#include <irxme/clean_start.hpp>
#include <irxme/vfs.hpp>
#include "../../ps3/emulator/save.hpp"
extern "C" {
#include <cdvdman.h>
#include <intrman.h>
#include <ioman.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
#include <thsemap.h>
}
IRX_ID("discfs", 1, 1);

constexpr int MAX_FILES = 2048, MAX_OPEN = 8, MAX_DEPTH = 8, SECTOR = 2048;
constexpr u32 CHUNK = 16;                // sectors per transfer, so the game gets its turn
constexpr int DRIVE_LOCK = -10;          // for sceCdSC()

struct Ent { u32 hash, sector, size; };
static Ent *ents;
static int n_ents, state;                // state: 0 not read yet, 1 ready, -1 failed
static int fs_sema;
static char root[64] = "mods";

// ---- sectors ---------------------------------------------------------------------
// The game reads in several steps, and gives up when somebody else reads in between. So this does what the system's own
// server for the game does: hold the driver's lock for all of it, and read with the function that doesn't ask for the lock.
static bool read_sectors(u32 sector, void *to, u32 count)
{
	int on = 1, off = 0, st;
	bool ok = false;
	sceCdSC(DRIVE_LOCK, &on);
	for (int i = 0; !ok && i < 8; i++) {
		sceCdRMode mode{};
		mode.trycount = 0; mode.spindlctrl = 1; mode.datapattern = 0;      // as fast as it goes, 2048 bytes
		if (i) DelayThread(1000 << i);
		CpuSuspendIntr(&st);
		const int started = sceCdRead0(sector, count, to, &mode, 0, nullptr);
		CpuResumeIntr(st);
		if (!started) continue;
		sceCdSync(0);
		ok = !sceCdGetError();
	}
	sceCdSC(DRIVE_LOCK, &off);
	if (!ok) printf("[discfs] can't read sector %d\n", (int)sector);
	return ok;
}
static u8 buffer[SECTOR] __attribute__((aligned(64)));
static u32 in_buffer = 0xFFFFFFFF;
static u8 *cached(u32 sector)
{
	if (sector == in_buffer) return buffer;
	in_buffer = 0xFFFFFFFF;
	if (!read_sectors(sector, buffer, 1)) return nullptr;
	in_buffer = sector;
	return buffer;
}
static u32 u32at(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

// ---- names, hashed as in irxmefs ---------------------------------------------------
static u32 low(u32 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
constexpr u32 H0 = 0x811C9DC5;
static u32 mix(u32 h, u32 c) { return (h ^ (low(c) & 0xff)) * 0x01000193u; }
// The same for "/A//B.BIN", "./a/b.bin" and "A\B.BIN".
static u32 hash_path(const char *p)
{
	u32 h = H0;
	bool fresh = true;                       // at the start of a path element
	while (*p) {
		if (*p == '/' || *p == '\\') { fresh = true; p++; continue; }
		if (fresh && *p == '.' && (!p[1] || p[1] == '/' || p[1] == '\\')) { p++; continue; }
		if (fresh && h != H0) h = mix(h, '/');
		fresh = false;
		h = mix(h, (u8)*p++);
	}
	return h;
}

// ---- folders -----------------------------------------------------------------------
struct Dir { u32 sector, size, at, hash; };
struct Item { const u8 *name; int length; u32 sector, size; bool folder; };
static bool next_item(Dir &d, Item &it)
{
	while (d.at < d.size) {
		const u8 *b = cached(d.sector + d.at / SECTOR);
		if (!b) return false;
		b += d.at % SECTOR;
		if (!b[0]) { d.at = (d.at / SECTOR + 1) * SECTOR; continue; }        // entries don't cross sectors
		d.at += b[0];
		it = { b + 33, b[32], u32at(b + 2), u32at(b + 10), (b[25] & 2) != 0 };
		if (it.length == 1 && it.name[0] <= 1) continue;                     // the folder itself and the one above
		for (int i = it.length - 1; i > 0; i--) if (it.name[i] == ';') { it.length = i; break; }
		if (it.length > 1 && it.name[it.length - 1] == '.') it.length--;     // a name without an extension
		return true;
	}
	return false;
}
static bool find_root(Dir &d)
{
	const u8 *v = cached(16);
	if (!v || memcmp(v + 1, "CD001", 5)) return false;
	d = { u32at(v + 156 + 2), u32at(v + 156 + 10), 0, H0 };
	for (const char *p = root; *p; ) {
		int n = 0;
		while (*p == '/') p++;
		while (p[n] && p[n] != '/') n++;
		if (!n) break;
		Item it;
		bool found = false;
		while (!found && next_item(d, it)) {
			found = it.folder && it.length == n;
			for (int i = 0; found && i < n; i++) found = low(it.name[i]) == low((u8)p[i]);
		}
		if (!found) return false;
		d = { it.sector, it.size, 0, H0 };
		p += n;
	}
	return true;
}
static int walk(const Dir &top, Ent *out)
{
	static Dir stack[MAX_DEPTH];
	int depth = 0, n = 0;
	Item it;
	stack[0] = top;
	while (depth >= 0) {
		if (!next_item(stack[depth], it)) { depth--; continue; }
		u32 h = stack[depth].hash;
		if (h != H0) h = mix(h, '/');
		for (int i = 0; i < it.length; i++) h = mix(h, it.name[i]);
		if (it.folder) {
			if (depth + 1 < MAX_DEPTH) stack[++depth] = { it.sector, it.size, 0, h };
			continue;
		}
		if (n == MAX_FILES) return n;
		if (out) out[n] = { h, it.sector, it.size };
		n++;
	}
	return n;
}

// ---- open files ----------------------------------------------------------------------
using irxme::vfs::File;
struct Fd { Ent *e; File *file; u32 pos; bool used, writing, append, changed; };
static Fd fds[MAX_OPEN];
static u8 bounce[512] __attribute__((aligned(16)));
static int read_below(Fd *x, u8 *p, int n)
{
	int done = 0;
	if (x->pos >= x->e->size) n = 0;
	else if ((u32)n > x->e->size - x->pos) n = x->e->size - x->pos;
	while (done < n) {
		const u32 sector = x->e->sector + x->pos / SECTOR, in = x->pos % SECTOR;
		u32 part, left = n - done;
		if (!in && left >= SECTOR && !((u32)(p + done) & 3)) {
			part = left / SECTOR < CHUNK ? left / SECTOR : CHUNK;
			if (!read_sectors(sector, p + done, part)) break;
			part *= SECTOR;
		} else {
			const u8 *b = cached(sector);
			if (!b) break;
			part = SECTOR - in < left ? SECTOR - in : left;
			memcpy(p + done, b + in, part);
		}
		done += part; x->pos += part;
	}
	return done || !n ? done : -5;
}

// ---- overlay.vfs, through the emulator's patch -----------------------------------------
constexpr const char *overlay_name = discsave::NAME;
// The PS3 has its own small cache for the IOP's memory: 128 sets with 4 lines of 128 bytes, always the oldest one goes. A line belongs to the
// set of its 512 bytes. So whatever is in a set is written back after reading eight other lines of it, from 64 KB and 128 KB further on.
static u32 written_back(const void *p, u32 size)
{
	const u32 first = (u32)p & 0x1FFFFF;
	asm volatile("" : : : "memory");            // everything is in there by now
	for (u32 a = first & ~511; a < first + size; a += 512)
		for (u32 i = 0; i < 8; i++) (void)*(const volatile u32 *)(0x80000000 | ((a + 0x10000 + i / 4 * 0x10000 + i % 4 * 128) & 0x1FFFFF));
	return first;
}
struct Drive {
	Fd at;
	discsave::Gather<Drive> gather{ *this };
	const u8 *ask(u32 command)               // a command is a sector that is read: never one from before
	{
		in_buffer = 0xFFFFFFFF;
		return read_sectors(at.e->sector + command, buffer, 1) ? buffer : nullptr;
	}
	bool file(u32 sec, void *p, u32 n)
	{
		at.pos = sec * 512;
		return read_below(&at, (u8 *)p, n * 512) == (int)(n * 512);
	}
	u32 settle(const void *p, u32 size) { return written_back(p, size); }
	bool read(u32 sec, void *p, u32 n) { return gather.read(sec, p, n); }
	bool write(u32 sec, const void *p, u32 n) { return gather.write(sec, p, n); }
	bool flush() { return gather.flush(); }
};
static constinit Drive drive{};
static u32 size_of(Ent *e) { return e->size; }
static bool whole(Ent *e)
{
	if (e->size && discsave::Writer<Drive>{ drive }.ready()) {
		int st;
		CpuSuspendIntr(&st);
		void *p = AllocSysMemory(0, sizeof(discsave::Block), nullptr);      // at a multiple of 256, as the system does it
		CpuResumeIntr(st);
		if (p) drive.gather.begin((discsave::Block *)p);      // without it saving is only slow
		return true;
	}
	printf("[discfs] mods can't save anything: %s\n", e->size ? "no overlay.vfs, or an emulator without the patch for it" : "no room on this disc");
	return false;
}
#define DRIVER "discfs"
#include "../host_device.hpp"

static int fs_start()
{
	Dir top;
	int st;
	if (!find_root(top)) { printf("[discfs] there is no folder %s on this disc\n", root); return -1; }
	n_ents = walk(top, nullptr);
	if (n_ents) {
		CpuSuspendIntr(&st);
		ents = (Ent *)AllocSysMemory(0, n_ents * sizeof(Ent), nullptr);
		CpuResumeIntr(st);
		if (!ents) { printf("[discfs] no memory for %d files\n", n_ents); return -1; }
		n_ents = walk(top, ents);
	}
	start_overlay();
	printf("[discfs] host: is %s on the disc, %d files%s\n", root, n_ents, n_ents == MAX_FILES ? " (limit reached, some are missing)" : "");
	return 1;
}

static iop_device_t dev = { "host", IOP_DT_FS, 1, "Mods on the disc", &ops };

extern "C" int _start(int argc, char *argv[])
{
	irxme::clean_start("discfs");
	for (u32 *l = *(u32 **)GetLoadcoreInternalData(); l; l = (u32 *)*l)
		if (!memcmp(l + 3, "hddfs\0\0", 8)) return MODULE_NO_RESIDENT_END;      // the mods are on the hard disk
	iop_sema_t s;
	if (argc > 1) strncpy(root, argv[1], sizeof(root) - 1);
	s.attr = 1; s.option = 0; s.initial = 1; s.max = 1;
	fs_sema = CreateSema(&s);
	DelDrv("host");
	return AddDrv(&dev) ? MODULE_NO_RESIDENT_END : MODULE_RESIDENT_END;
}
