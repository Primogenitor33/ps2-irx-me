// Optional module for a real console, which has no log window. Before the game starts, it shows
// on the TV how loading the mods went ("log"), or checks every part of the SDK and the drive.
// After a check it keeps reading from the drive while the game boots, and writes what happened
// into the game's own "Checking memory card" message.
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
// Persona 3 FES: "Checking memory card (8MB)", 32 bytes, then 32 for the second line. Other games: nothing.
constexpr u32 memory_card_text = game.crc == 0x94A82AAA ? 0x006B3860 : 0;
constexpr u32 GREEN = 0x40FF40, RED = 0x4040FF, WHITE = 0xE0E0E0, YELLOW = 0x40E0FF, BLUE = 0x501808;
constexpr int LARGE = 1024 * 1024, BLOCK = 16384;
static u8 *buffer;                                    // only while testing, a game may need the memory
static int line, failed, seconds = 20;
static u32 text_in_ee;
static char a_file[64];                                 // one of the replaced files, to see if it is found
static bool from_disc;                                // started with "disc": the mods are on a disc, where nothing can be written
static bool only_log;                                 // started with "log": show how loading the real mods went
static char problems[768], messages[1536];              // whole lines
static int missed_problems, missed_messages;            // had no room there
static bool is_problem(const char *s)
{
	for (; *s; s++) if (!strncmp(s, "not loaded", 10) || !strncmp(s, "failed", 6) || !strncmp(s, "cannot", 6) || !strncmp(s, "can't", 5) || !strncmp(s, "warning", 7)) return true;
	return false;
}
static void remember(const char *s)
{
	if (!strncmp(s, "[irxme] ", 8)) s += 8;
	const bool bad = is_problem(s);
	char *to = bad ? problems : messages;
	const int used = strlen(to), room = bad ? sizeof(problems) : sizeof(messages);
	if (used + (int)strlen(s) < room) strcpy(to + used, s);
	else (bad ? missed_problems : missed_messages)++;
}

static void show(int column, int row, const char *s, u32 ink)
{
	irxme::write(text_in_ee, s, strlen(s) + 1);
	call(ee::screen_text, 38 + column * 12, 24 + row * 18, text_in_ee, ink, BLUE);
}
static void result(bool ok, const char *what)
{
	printf("[screen] %s: %s\n", what, ok ? "ok" : "FAILED");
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
static const char *hooks()                                // what went wrong, or null
{
	static char text[40];
	const int id = hook(ee::plain, before, after);
	if (id < 0) { sprintf(text, "HOOK A FUNCTION: ERROR %x", id); return text; }
	const int hooked = call(ee::call_plain, 7), removed = unhook(id), plain = call(ee::call_plain, 7);
	if (hooked == 310 && seen == 7 && !removed && plain == 26) return nullptr;
	sprintf(text, "HOOK A FUNCTION: %d %d %x %d", hooked, seen, removed, plain);      // should be 310 7 0 26
	return text;
}
static bool native() { return hook_native(ee::redirected, ee::replacement, ee::original_native_slot) >= 0 && call(ee::call_redirected, 4) == 1009; }
static bool names() { return publish("irxme.test", ee::plain) == 0 && published("irxme.test") == ee::plain && !published("irxme.nobody"); }

// ---- the drive ------------------------------------------------------------------------
static u32 expected(u32 i) { return i * 0x9E3779B1u ^ i >> 7; }      // word i of large.bin, as tools/console.cpp writes it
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

// Everything written goes into overlay.vfs, see docs/HARDWARE.md.
static int create(const char *name) { return open(name, O_WRONLY | O_CREAT | O_TRUNC); }
static bool writing(int &speed)
{
	constexpr int SIZE = 128 * 1024;
	int fd = create("host:console/pattern.bin");
	if (fd < 0) return false;
	auto pattern = [](u32 from, int bytes) { for (int i = 0; i < bytes / 4; i++) reinterpret_cast<u32 *>(buffer)[i] = expected(from / 4 + i); };
	bool ok = true;
	u32 spent = 0, t;
	for (int done = 0; ok && done < SIZE; done += BLOCK) {
		pattern(done, BLOCK);
		t = now();
		ok = ::write(fd, buffer, BLOCK) == BLOCK;
		spent += now() - t;
	}
	t = now();
	ok = close(fd) >= 0 && ok;
	spent += now() - t;
	speed = spent ? SIZE / 1024 * 1000 / spent : 0;
	if ((fd = open("host:console/pattern.bin", O_RDWR)) < 0) return false;            // a piece of it again, across blocks
	pattern(400000, 5000);
	ok = ok && lseek(fd, 30001, SEEK_SET) == 30001 && ::write(fd, buffer, 5000) == 5000;
	ok = close(fd) >= 0 && ok;
	if ((fd = open("host:Console\\Pattern.BIN", O_RDONLY)) < 0) return false;
	ok = ok && lseek(fd, 0, SEEK_END) == SIZE && !lseek(fd, 0, SEEK_SET);
	for (int done = 0; ok && done < SIZE; done += BLOCK) {
		ok = ::read(fd, buffer, BLOCK) == BLOCK;
		if (done == 16384) {
			for (int i = 0; ok && i < BLOCK; i++) {
				int at = done + i, inside = at - 30001;
				u32 w = inside >= 0 && inside < 5000 ? expected((400000 + inside) / 4) : expected(at / 4);
				ok = buffer[i] == static_cast<u8>(w >> (inside >= 0 && inside < 5000 ? inside & 3 : at & 3) * 8);
			}
		} else if (done != 32768) ok = ok && right(done, BLOCK);
	}
	close(fd);
	return ok;
}
static bool changing()                                                // a file of the mods folder, then delete it, then a new one
{
	static const char name[] = "host:test/change.txt", text[] = "IRXME-KIT test file";
	int fd = open(name, O_RDWR);
	if (fd < 0) return false;
	bool ok = ::write(fd, const_cast<char *>("CHANGED"), 7) == 7;
	ok = close(fd) >= 0 && ok;
	fd = open(name, O_RDONLY);
	ok = ok && fd >= 0 && ::read(fd, buffer, 64) >= 19 && !memcmp(buffer, "CHANGEDIT test file", 19);
	if (fd >= 0) close(fd);
	ok = ok && remove(name) >= 0 && open(name, O_RDONLY) < 0;
	fd = create(name);
	ok = fd >= 0 && ::write(fd, const_cast<char *>(text), 19) == 19 && close(fd) >= 0 && ok;
	return ok;
}
static int starts()                                                   // how often this ran, 0 if that can't be kept
{
	static const char name[] = "host:console/starts.txt";
	char s[16] = "";
	if (int fd = open(name, O_RDONLY); fd >= 0) { int n = ::read(fd, s, 15); close(fd); s[n > 0 ? n : 0] = 0; }
	int count = strtol(s, nullptr, 10) + 1;
	sprintf(s, "%d", count);
	int fd = create(name), n = strlen(s);
	if (fd < 0) return 0;
	bool ok = ::write(fd, s, n) == n;
	return close(fd) >= 0 && ok ? count : 0;
}

// ---- while the game runs ----------------------------------------------------------------
static volatile int frames, modules, reads, bad;
static void frame(void *) { frames = frames + 1; }
static void module(Context &) { modules = modules + 1; }
static void background(void *)
{
	static char one[40], two[40];
	bool ours = memory_card_text && read_string(one, memory_card_text, sizeof(one)) > 0 && !strcmp(one, "Checking memory card (8MB)");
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
	printf("[screen] running: %d modules, %d frames, %d reads, %d errors\n", modules, frames, reads, bad);
	ExitDeleteThread();
}

static void countdown();
constexpr int WIDTH = 46, LAST = 18;                      // letters in a line, and the last line for messages
static void show_message(const char *p, const char *e, u32 ink)
{
	char s[WIDTH + 1];
	for (bool first = true; p < e && line <= LAST; first = false) {
		int n = 0, room = first ? WIDTH : WIDTH - 2;
		for (; n < room && p + n < e; n++) s[n] = p[n] >= 'a' && p[n] <= 'z' ? p[n] - 32 : p[n];
		s[n] = 0;
		show(first ? 0 : 2, line++, s, ink);
		p += n;
	}
}
static const char *end_of(const char *p) { while (*p && *p != '\n') p++; return p; }
static void show_more(int n, const char *what, u32 ink)
{
	char s[WIDTH + 1];
	sprintf(s, "AND %d MORE%s", n, what);
	show(0, line++, s, ink);
}
// The problems come first. The mods that loaded get a line each if there is room, otherwise several share one.
static void show_log()
{
	int good = missed_messages, more = missed_problems;
	for (const char *p = messages, *e; *p; p = *e ? e + 1 : e) { e = end_of(p); good++; }
	for (const char *p = problems, *e; *p; p = *e ? e + 1 : e) {
		e = end_of(p);
		failed++;
		if (line + (e - p + WIDTH - 1) / WIDTH < LAST - (good ? 4 : 0)) show_message(p, e, RED); else more++;      // leaves some for the others
	}
	failed += missed_problems;
	if (more) show_more(more, " PROBLEMS", RED);
	const bool share = good > LAST + 1 - line;
	char s[WIDTH + 1] = "";
	int shown = 0, waiting = 0;                              // names in s
	for (const char *p = messages, *e; *p; p = *e ? e + 1 : e) {
		e = end_of(p);
		if (!share) { show_message(p, e, WHITE); shown++; continue; }
		const char *end = p;
		while (end < e && *end != ':') end++;                // only the name
		int n = end - p > WIDTH - 2 ? WIDTH - 2 : end - p, used = strlen(s);
		if (used && used + 2 + n > WIDTH) {
			if (line >= LAST) break;                         // the last one says how many are missing
			show_message(s, s + used, WHITE);
			shown += waiting; waiting = used = s[0] = 0;
		}
		if (used) { strcpy(s + used, ", "); used += 2; }
		memcpy(s + used, p, n); s[used + n] = 0;
		waiting++;
	}
	if (waiting && (line < LAST || (line == LAST && shown + waiting == good))) { show_message(s, s + strlen(s), WHITE); shown += waiting; }
	if (shown < good && line <= LAST) show_more(good - shown, "", WHITE);
	line++;
	if (a_file[0]) {
		char t[96];
		strcpy(t, "host:"); strcat(t, a_file);
		int fd = open(t, O_RDONLY), n = -1;
		if (fd >= 0) { n = lseek(fd, 0, SEEK_END); close(fd); }
		sprintf(t, n < 0 ? "%s: NOT THERE" : "%s: %d BYTES", a_file, n);
		show(0, line++, t, n < 0 ? RED : GREEN);
	}
	if (failed) show(0, line++, "RED LINES ARE PROBLEMS.", YELLOW); else seconds = 15;      // a TV can take some of that to show the new picture
	countdown();
}

static void run()
{
	char s[64], rom[20] = "?";
	bool ok = install(ee::payload) == 0;
	text_in_ee = alloc(128);
	if (!ok || !text_in_ee || call(ee::screen_start, BLUE)) { printf("[screen] no screen\n"); return; }
	if (int fd = open("rom0:ROMVER", O_RDONLY); fd >= 0) { int n = ::read(fd, rom, 14); close(fd); rom[n > 0 ? n : 0] = 0; }
	sprintf(s, "PS2-IRX-ME %s", version);
	for (char *c = s; *c; c++) if (*c == '\n' || *c == '\r') *c = 0;
	show(0, 0, s, YELLOW); show(strlen(s) + 1, 0, only_log ? "LOADING THE MODS" : "HARDWARE TEST", YELLOW);
	sprintf(s, "%s  CONSOLE %s", game.id, rom);
	show(0, 1, s, WHITE);
	line = 3;
	if (only_log) {
		show_log();
		return;
	}
	result(true, "LOADER, CORE AND SCREEN");
	result(memory(), "READ AND WRITE GAME MEMORY");
	result(call(ee::plain, 5, 1.5f) == 18, "CALL A FUNCTION");
	const char *wrong = hooks();
	result(!wrong, wrong ? wrong : "HOOK A FUNCTION");
	result(native(), "REDIRECT A FUNCTION");
	result(names(), "FIND A PLUGIN BY NAME");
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
		if (from_disc) result(create("host:console/starts.txt") < 0, "WRITING IS REFUSED");
		else {
			ok = writing(speed);
			sprintf(s, "WRITE 128 KB, %d KB/S", speed);
			result(ok, s);
			result(changing(), "CHANGE AND DELETE A FILE");
			int n = starts();
			sprintf(s, n == 1 ? "KEEP IT: FIRST START, NOW TRY AGAIN" : "KEEP IT: START NUMBER %d", n);
			result(n > 0, s);
		}
	}
	line++;
	sprintf(s, "MEMORY LEFT: IOP %d KB, LARGEST %d KB", (int)QueryTotalFreeMemSize() / 1024, (int)QueryMaxFreeMemSize() / 1024);
	show(0, line++, s, WHITE);
	if (failed) sprintf(s, "%d FAILED", failed); else strcpy(s, "ALL TESTS PASSED");
	show(0, line++, s, failed ? RED : GREEN);
	show(0, line++, "TAKE A PHOTO OF THIS SCREEN.", YELLOW);
	printf("[screen] result: %d failed\n", failed);
	countdown();
}
static void countdown()
{
	char s[64];
	for (int i = seconds; i > 0; i--) {                               // the core gives up after 10 s of silence
		sprintf(s, "THE GAME STARTS IN %d SECONDS  ", i);
		show(0, line, s, WHITE);
		DelayThread(1000000);
	}
	call(ee::screen_start, 0);                                         // leave a black picture

	if (only_log) return;
	hook(game.any_module_load(), module);
	on_frame(frame);
	iop_thread_t t{};
	t.attr = TH_C; t.thread = background; t.stacksize = 0x1000; t.priority = 60;
	StartThread(CreateThread(&t), nullptr);
}

IRXME_PLUGIN("screen", 1, 0)
{
	for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "wait=", 5)) seconds = strtol(argv[i] + 5, nullptr, 10);
		else if (!strncmp(argv[i], "file=", 5)) strncpy(a_file, argv[i] + 5, sizeof(a_file) - 1);          // argv is gone after this
		else if (!strcmp(argv[i], "disc")) from_disc = true;
		else if (!strcmp(argv[i], "log")) { only_log = true; on_message(remember); }
	if (!only_log && !(buffer = static_cast<u8 *>(AllocSysMemory(0, BLOCK, nullptr)))) return MODULE_NO_RESIDENT_END;
	return on_loaded(run) < 0 ? MODULE_NO_RESIDENT_END : MODULE_RESIDENT_END;
}
