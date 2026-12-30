// HostFS for Ratchet & Clank. The disc has no file names, only a table of contents
// with the position and size of everything. So a file here is called after its
// position on the disc: disc/38f6.bin replaces what starts at sector 0x38f6.
// "irxme disc entries ISO" lists them, and gets them out.
//
// When the game has read the table, entries with a replacement get a made-up
// position far behind the end of the disc and the replacement's size, so it can be
// larger than the original. Reads from such a position are answered from the file.
//
// Speech and music are read by the sound driver on the IOP itself. Those can't be
// replaced yet.
#include <hostfs.hpp>
#include <rac1/rac1.hpp>
extern "C" {
#include <sysmem.h>
#include <intrman.h>
#include <thsemap.h>
}
using namespace irxme;

constexpr u32 SECTOR = 2048, FAR = 0x10000000;       // position = FAR + number << 20 + sector
constexpr int MAX = 255;
struct File { u32 sector, size; };
static u32 files;                                    // File[MAX] in main RAM, there is little IOP memory in this game
static int count, opened = -1, fd = -1, lock;
// This game leaves mods little IOP memory, so only 4 KB are taken for good. While entries are changed they hold these
// two. When the game reads, files go through here in pieces, and small pieces are slow over USB: with 16 KB it's twice as
// fast as with 4. So more_room() takes a larger buffer from what is left when all other mods have theirs.
alignas(64) static u8 small[4096];
static u32 (&pairs)[128] = reinterpret_cast<u32 (&)[128]>(small);
static File (&list)[MAX] = reinterpret_cast<File (&)[MAX]>(small[sizeof(pairs)]);
static_assert(sizeof(pairs) + sizeof(list) <= sizeof(small));
static u8 *buffer = small;
static u32 room = sizeof(small);
static void more_room()
{
	constexpr int KEEP = 8192;                              // for what is only needed later, like writing files
	const int left = (int)QueryTotalFreeMemSize() - (int)game.iop_reserve() - KEEP;
	int st;
	for (int size = 16384; size > (int)sizeof(small); size /= 2) {
		if (left < size) continue;
		CpuSuspendIntr(&st);
		void *p = AllocSysMemory(0, size, nullptr);
		CpuResumeIntr(st);
		if (!p) continue;
		buffer = static_cast<u8 *>(p);
		room = size;
		break;
	}
	printf("[HostFs] reads %d KB at a time\n", (int)room / 1024);
}

static hostfs::Path path_of(u32 sector)
{
	char name[32];
	sprintf(name, "disc/%x.bin", (int)sector);
	hostfs::Path p;
	p << name;
	return p;
}

// The entry {position, size} at ee, size in sectors or in bytes. Changes it if there is a file.
static bool redirect(u32 ee, u32 position, u32 size, bool bytes)
{
	if (!position || !size || position >= FAR) return false;
	int n = 0;
	while (n < count && list[n].sector != position) n++;
	if (n == count) {
		char name[16];
		if (count == MAX) return false;
		sprintf(name, "sector %x", (int)position);
		hostfs::Path p = path_of(position);
		if (!p.exists(name)) return false;
		u32 first = 0;
		int f = open(p.c_str(), O_RDONLY);
		int length = lseek(f, 0, SEEK_END);
		lseek(f, 0, SEEK_SET);
		if (length >= 4 && ::read(f, &first, 4) == 4 && !memcmp(&first, "VAGp", 4)) {
			printf("[HostFs] %s: speech and music can't be replaced yet\n", p.c_str());
			length = 0;
		}
		close(f);
		if (length <= 0) return false;
		list[count] = { position, (u32)length };
		if (irxme::write(files + count * sizeof(File), &list[count], sizeof(File)) < 0) return false;
		count++;
	}
	u32 now[2] = { FAR | (u32)n << 20, bytes ? list[n].size : (list[n].size + SECTOR - 1) / SECTOR };
	return irxme::write(ee, now, sizeof(now)) == 0;
}
static void redirect_all(u32 table, u32 from, u32 to, bool bytes)
{
	if (irxme::read(list, files, sizeof(list)) < 0) return;
	for (u32 at = from; at < to; at += sizeof(pairs)) {
		u32 length = to - at < sizeof(pairs) ? to - at : sizeof(pairs);
		if (irxme::read(pairs, table + at, length) < 0) return;
		for (u32 i = 0; i < length / 8; i++) redirect(table + at + i * 8, pairs[2 * i], pairs[2 * i + 1], bytes);
	}
}
static void redirect_contents()
{
	if (get<u32>(rac1::contents) != 1 || get<u32>(rac1::contents + 4) != 0x2960) return;   // not read yet
	WaitSema(lock);
	redirect_all(rac1::contents, 0x0008, 0x0F00, false);
	redirect_all(rac1::contents, 0x12C0, 0x17F8, false);
	redirect_all(rac1::contents, 0x17F8, 0x1AB8, true);        // movies
	redirect_all(rac1::contents, 0x28C8, 0x2960, false);       // levels
	printf("[HostFs] %d of the disc's files are replaced\n", count);
	SignalSema(lock);
}
static void contents_read(Context &) { redirect_contents(); }
static void level_read(Context &)                              // a level's own table: up to 9 entries are in use
{
	WaitSema(lock);
	redirect_all(rac1::level_contents, 0x0008, 0x0058, false);
	SignalSema(lock);
}

// (sector, count, buffer): true if it was one of ours.
static bool answer(u32 sector, u32 sectors, u32 to)
{
	u32 n = sector >> 20 & 0xFF, at = (sector & 0xFFFFF) * SECTOR, left = sectors * SECTOR;
	if (sector < FAR || n >= (u32)count) return false;
	WaitSema(lock);
	const u32 position = get<u32>(files + n * sizeof(File));
	if (opened != (int)n) {
		if (fd >= 0) close(fd);
		fd = open(path_of(position).c_str(), O_RDONLY);
		opened = fd >= 0 ? (int)n : -1;
	}
	if (hostfs::verbose > 1) printf("[HostFs] %x.bin: %d sectors from %d\n", (int)position, (int)sectors, (int)(at / SECTOR));
	if (fd >= 0) lseek(fd, at, SEEK_SET);
	while (left) {
		int want = left < room ? left : room, got = fd >= 0 ? ::read(fd, buffer, want) : 0;
		if (got < 0) got = 0;
		if (got < want) memset(buffer + got, 0, want - got);   // behind the end of the file
		left -= want;
		// The game hands this memory to the graphics chip, so the last piece also writes the cache back.
		if (left) irxme::write(to, buffer, want);
		else patch_code(to, buffer, want);
		to += want;
	}
	SignalSema(lock);
	return true;
}
static void before_read(Context &ctx)
{
	if (answer(ctx.r[A0], ctx.r[A1], ctx.r[A2])) ctx.skip_and_return(1);   // finished already, no error
}
static void before_safe_read(Context &ctx)
{
	if (!answer(ctx.r[A0], ctx.r[A1], ctx.r[A2])) return;
	if (get<int>(rac1::snd_streaming)) {                   // looks like a read that has just finished: the game is
		put(rac1::snd_read_status, 0);                 // then told so by a callback
		put(rac1::snd_read_status + 16, 0);
		put(rac1::snd_read_pending, 1);
		put(rac1::snd_read_pending + 4, 0);
	}
	ctx.skip_and_return(1);
}

IRXME_PLUGIN("rac1_hostfs", 1, 0)
{
	iop_sema_t s{};
	s.initial = s.max = 1;
	hostfs::arguments(argc, argv);
	if (!(files = alloc(sizeof(list))) || (lock = CreateSema(&s)) < 0) return MODULE_NO_RESIDENT_END;
	if (hook(rac1::sceCdRead, before_read) < 0 || hook(rac1::snd_StreamSafeCdRead, before_safe_read) < 0
	    || hook(rac1::read_contents, nullptr, contents_read) < 0 || hook(rac1::read_level_contents, nullptr, level_read) < 0)
		printf("[HostFs] some hooks failed, replacements may be incomplete\n");
	on_loaded(more_room);
	redirect_contents();                                   // it was read just before the first module
	return MODULE_RESIDENT_END;
}
