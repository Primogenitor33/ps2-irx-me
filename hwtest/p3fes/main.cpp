// Hardware test. Checks every part of the SDK and the drive, and shows the result
// on the TV before the game starts, because a console has no log to look at.
// Afterwards it keeps reading from the drive while the game boots, and writes what
// happened into the game's own "Checking memory card" message.
#include <irxme.hpp>
#include <ee.hpp>
extern "C" {
#include <ioman.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
}
using namespace irxme;

static const char version[] = {
#embed "../../VERSION"
	, 0 };
constexpr u32 memory_card_text = 0x006B3860;          // "Checking memory card (8MB)", 32 bytes, then 32 for the second line
constexpr u32 GREEN = 0x40FF40, RED = 0x4040FF, WHITE = 0xE0E0E0, YELLOW = 0x40E0FF, BLUE = 0x501808;
constexpr int LARGE = 1024 * 1024, BLOCK = 16384;
static u8 buffer[BLOCK] __attribute__((aligned(64)));
static int line, failed, seconds = 20;
static u32 text_in_ee;

static void show(int column, int row, const char *s, u32 ink)
{
	irxme::write(text_in_ee, s, strlen(s) + 1);
	call(ee::screen_text, 38 + column * 12, 24 + row * 18, text_in_ee, ink, BLUE);
}
static void result(bool ok, const char *what)
{
	printf("[hwtest] %s: %s\n", what, ok ? "ok" : "FAILED");
	show(0, line, ok ? "OK" : "FAILED", ok ? GREEN : RED);
	show(8, line++, what, WHITE);
	if (!ok) failed++;
}

// ---- the parts of the SDK -----------------------------------------------------------
static bool memory()
{
	u32 at = alloc(BLOCK + 64);
	static u8 back[1024];
	bool ok = at != 0;
	for (int i = 0; i < BLOCK; i++) buffer[i] = i * 7 + (i >> 8);
	ok = ok && irxme::write(at, buffer, BLOCK) == 0;
	for (int shift = 0; ok && shift < 20; shift++) {
		ok = irxme::write(at + shift, buffer + 20 - shift, 1000 + shift) == 0 && irxme::read(back, at + shift, 1000 + shift) == 0
			&& !memcmp(back, buffer + 20 - shift, 1000 + shift);
	}
	for (int i = 2048; ok && i < BLOCK; i += 1024) ok = irxme::read(back, at + i, 1024) == 0 && !memcmp(back, buffer + i, 1024);
	if (at) free(at);
	return ok;
}
static int seen;
static void before(Context &c) { seen = c.r[A0]; c.r[A0] = 100; }
static void after(Context &c) { c.r[V0] = c.r[V0] + 5; }
static bool hooks()
{
	int id = hook(ee::plain, before, after);
	bool ok = id >= 0 && call(ee::call_plain, 7) == 310 && seen == 7;
	return id >= 0 && unhook(id) == 0 && ok && call(ee::call_plain, 7) == 26;
}
static bool native() { return hook_native(ee::redirected, ee::replacement, ee::original_native_slot) >= 0 && call(ee::call_redirected, 4) == 1009; }

// ---- the drive ------------------------------------------------------------------------
static u32 expected(u32 i) { return i * 0x9E3779B1u ^ i >> 7; }      // word i of large.bin, as tools/kit.cpp writes it
static bool right(u32 position, int bytes)
{
	for (int i = 0; i < bytes / 4; i++) if (reinterpret_cast<u32 *>(buffer)[i] != expected(position / 4 + i)) return false;
	return true;
}
static bool small_file(const char *name)
{
	int fd = open(name, O_RDONLY);
	if (fd < 0) return false;
	int n = ::read(fd, buffer, 64);
	close(fd);
	return n >= 9 && !memcmp(buffer, "IRXME-KIT", 9);
}
static u32 now()                                                      // milliseconds
{
	iop_sys_clock_t c; u32 s, us;
	GetSystemTime(&c); SysClock2USec(&c, &s, &us);
	return s * 1000 + us / 1000;
}
static bool large_file(int &speed)
{
	int fd = open("host:test/large.bin", O_RDONLY), done = 0;
	if (fd < 0) return false;
	bool ok = lseek(fd, 0, SEEK_END) == LARGE && lseek(fd, 0, SEEK_SET) == 0;
	u32 spent = 0;
	for (; ok && done < LARGE; done += BLOCK) {
		u32 t = now();
		ok = ::read(fd, buffer, BLOCK) == BLOCK;
		spent += now() - t;
		ok = ok && right(done, BLOCK);
	}
	close(fd);
	speed = spent ? LARGE / 1024 * 1000 / spent : 0;
	return ok;
}
static bool seeking()
{
	int fd = open("host:test/large.bin", O_RDONLY);
	bool ok = fd >= 0;
	u32 where = 12345;
	for (int i = 0; ok && i < 60; i++) {
		where = where * 1103515245 + 12345;
		int position = (where >> 8) % (LARGE - 4096) & ~3;
		ok = lseek(fd, position, SEEK_SET) == position && ::read(fd, buffer, 3000) == 3000 && right(position, 3000);
	}
	if (fd >= 0) close(fd);
	return ok;
}

// ---- while the game runs ----------------------------------------------------------------
static volatile int frames, modules, reads, bad;
static void frame(void *) { frames = frames + 1; }
static void module(Context &) { modules = modules + 1; }
static void background(void *)
{
	static char one[40], two[40];
	bool ours = read_string(one, memory_card_text, sizeof(one)) > 0 && !strcmp(one, "Checking memory card (8MB)");
	int fd = open("host:test/large.bin", O_RDONLY);
	for (int i = 0; i < 160; i++) {                                    // about 40 seconds
		if (fd >= 0) {
			int position = i % (LARGE / BLOCK) * BLOCK;
			if (lseek(fd, position, SEEK_SET) != position || ::read(fd, buffer, BLOCK) != BLOCK || !right(position, BLOCK)) bad = bad + 1;
			reads = reads + 1;
		}
		if (ours) {
			sprintf(one, "IRXME: %d modules, %d frames", modules, frames);
			sprintf(two, fd >= 0 ? "%d reads, %d errors" : "drive not readable", reads, bad);
			irxme::write(memory_card_text, one, 32);
			irxme::write(memory_card_text + 32, two, 32);
		}
		DelayThread(240000);
	}
	if (fd >= 0) close(fd);
	printf("[hwtest] running: %d modules, %d frames, %d reads, %d errors\n", modules, frames, reads, bad);
	ExitDeleteThread();
}

static void run()
{
	char s[64], rom[20] = "?";
	bool ok = install(ee::payload) == 0;
	text_in_ee = alloc(128);
	if (!ok || !text_in_ee || call(ee::screen_start, BLUE)) { printf("[hwtest] no screen\n"); return; }
	if (int fd = open("rom0:ROMVER", O_RDONLY); fd >= 0) { int n = ::read(fd, rom, 14); close(fd); rom[n > 0 ? n : 0] = 0; }
	sprintf(s, "PS2-IRX-ME %s", version);
	for (char *c = s; *c; c++) if (*c == '\n' || *c == '\r') *c = 0;
	show(0, 0, s, YELLOW); show(strlen(s) + 1, 0, "HARDWARE TEST", YELLOW);
	sprintf(s, "%s  CONSOLE %s", game.id, rom);
	show(0, 1, s, WHITE);
	line = 3;
	result(true, "LOADER, CORE AND SCREEN");
	result(memory(), "READ AND WRITE GAME MEMORY");
	result(call(ee::plain, 5, 1.5f) == 18, "CALL A FUNCTION");
	result(hooks(), "HOOK A FUNCTION");
	result(native(), "REDIRECT A FUNCTION");
	line++;
	bool drive = small_file("host:test/small.txt");
	result(drive, "FIND THE MODS FOLDER ON THE DRIVE");
	if (drive) {
		int speed = 0;
		result(small_file("host:test/Folder one/Folder two/A long file name.txt"), "FOLDERS AND LONG NAMES");
		int fd = open("host:test/not there.txt", O_RDONLY);
		result(fd < 0, "MISSING FILE IS REPORTED");
		if (fd >= 0) close(fd);
		ok = large_file(speed);
		sprintf(s, "READ 1 MB, %d KB/S", speed);
		result(ok, s);
		result(seeking(), "JUMP AROUND IN A FILE");
	}
	line++;
	sprintf(s, "MEMORY LEFT: IOP %d KB, LARGEST %d KB", (int)QueryTotalFreeMemSize() / 1024, (int)QueryMaxFreeMemSize() / 1024);
	show(0, line++, s, WHITE);
	line++;
	if (failed) sprintf(s, "%d FAILED", failed); else strcpy(s, "ALL TESTS PASSED");
	show(0, line++, s, failed ? RED : GREEN);
	show(0, line++, "TAKE A PHOTO OF THIS SCREEN.", YELLOW);
	printf("[hwtest] result: %d failed\n", failed);
	for (int i = seconds; i > 0; i--) {                               // the core gives up after 10 s of silence
		sprintf(s, "THE GAME STARTS IN %d SECONDS  ", i);
		show(0, line, s, WHITE);
		DelayThread(1000000);
	}
	hook(game.load_module_hook, module);
	on_frame(frame);
	iop_thread_t t{};
	t.attr = TH_C; t.thread = background; t.stacksize = 0x1000; t.priority = 60;
	StartThread(CreateThread(&t), nullptr);
}

IRXME_PLUGIN("hwtest", 1, 0)
{
	for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "wait=", 5)) seconds = strtol(argv[i] + 5, nullptr, 10);
	return on_loaded(run) < 0 ? MODULE_NO_RESIDENT_END : MODULE_RESIDENT_END;
}
