/*
 * irxmefs.irx - makes the drive Neutrino runs from readable as "host:" while the
 * game is running, so that the core and all plugins work as they do in PCSX2.
 *
 * Neutrino keeps the block device driver (USB, MX4SIO, ATA, ...) loaded, but no
 * file system. This module must be loaded after fhi_bd.irx and before the
 * drivers. It takes the place of fhi_bd's "bdm" library functions, so it sees
 * the device first, and passes a stand-in on to Neutrino. Both then share the
 * device through one semaphore.
 *
 * FAT32 and exFAT, MBR or no partition table, and the PS2's own hard
 * disk format: APA partitions with PFS. There the folder is looked for in every
 * PFS partition, the first one that has it is used. In a partition called mods
 * or +mods, /mods/p3fes can also be just /p3fes. The folder given with
 * root= is read once and kept as a list of name hashes, so that looking for a
 * file that isn't there costs no disk access.
 *
 * The drive's file system is only ever read. If the folder has a file "overlay.vfs",
 * made with "irxme vfs create", it is laid over the folder: what is written, changed or
 * deleted through host: goes in there (include/irxme/vfs.hpp), and what is in there is
 * found first. The files underneath stay as they are.
 *
 * OWN_DISK: hw/hddfs, which has the PS2's hard disk for itself.
 */
#define IRXME_ANY_GAME
#include <irxme.hpp>
#include <irxme/vfs.hpp>
#include <irxme/clean_start.hpp>
extern "C" {
#include <intrman.h>
#include <ioman.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
#include <thsemap.h>
#include <bdm.h>
#ifdef OWN_DISK
#include <atad.h>
#endif
}

inline void *operator new(__SIZE_TYPE__, void *p) { return p; }
#ifdef OWN_DISK
IRX_ID("hddfs", 1, 1);
#else
IRX_ID("irxmefs", 1, 1);
#endif

constexpr int MAX_FILES = 1024, MAX_OPEN = 8, MAX_DEPTH = 8;
constexpr u32 CHUNK = 32;            // sectors per transfer, so the game gets its turn

struct Ent { u32 hash, clus, size, contig; };
constexpr u32 UNKNOWN = 0xFFFFFFFF;  // a size that hasn't been looked up yet, see size_of()
static Ent *ents;
static int n_ents, clash, state;     /* state: 0 not read yet, 1 ready, -1 failed */
static char root[128] = "/", partition[33];   /* any, unless given */

/* ---- the device, shared with Neutrino ----------------------------------- */
static struct block_device *real, proxy;
static int io_sema, fs_sema;

static int locked(struct block_device *bd, int wr, u64 sec, void *buf, u16 n)
{
	int r;
	(void)bd;
	WaitSema(io_sema);
	r = !real ? -1 : wr ? real->write(real, sec, buf, n) : real->read(real, sec, buf, n);
	SignalSema(io_sema);
	return r;
}
static int p_read(struct block_device *bd, u64 s, void *b, u16 n) { return locked(bd, 0, s, b, n); }
static int p_write(struct block_device *bd, u64 s, const void *b, u16 n) { return locked(bd, 1, s, (void *)b, n); }
static void p_flush(struct block_device *bd) { (void)bd; WaitSema(io_sema); if (real) real->flush(real); SignalSema(io_sema); }
[[maybe_unused]] static int p_stop(struct block_device *bd) { int r = 0; (void)bd; WaitSema(io_sema); if (real) r = real->stop(real); SignalSema(io_sema); return r; }

#ifdef OWN_DISK
static int ata_read(struct block_device *, u64 sec, void *buf, u16 n) { return sceAtaDmaTransfer(0, buf, (u32)sec, n, ATA_DIR_READ) ? -1 : n; }
static int ata_write(struct block_device *, u64 sec, const void *buf, u16 n) { return sceAtaDmaTransfer(0, (void *)buf, (u32)sec, n, ATA_DIR_WRITE) ? -1 : n; }
static void ata_flush(struct block_device *) { sceAtaFlushCache(0); }
#else
static char drive_name[8];                   /* any, unless given */
static void (*next_connect)(struct block_device *);
static void (*next_disconnect)(struct block_device *);
static void on_connect(struct block_device *bd)
{
	if (real || bd->parNr || (drive_name[0] && strncmp(bd->name, drive_name, strlen(drive_name)))) { next_connect(bd); return; }
	proxy = *bd;
	proxy.read = p_read; proxy.write = p_write; proxy.flush = p_flush; proxy.stop = p_stop;
	real = bd;
	if (!drive_name[0]) next_connect(&proxy);                // with drive= the game is on another one
}
static void on_disconnect(struct block_device *bd)
{
	if (bd != real) { next_disconnect(bd); return; }
	if (!drive_name[0]) next_disconnect(&proxy);             // this would block the game's drive for good
	WaitSema(io_sema); real = 0; SignalSema(io_sema);
}
#endif

/* ---- sectors and clusters ------------------------------------------------ */
static u32 fat_lba, data_lba, spc, n_clus, root_clus, part;
static int exfat;
static int pfs;                          /* clusters are PFS zones then, numbered by their first sector */
static u8 sec_buf[512] __attribute__((aligned(16)));
static u32 sec_no = 0xFFFFFFFF;

static int rd(u32 lba, void *buf, int n) { return proxy.read(&proxy, lba, buf, n) == n ? 0 : -1; }
static int wr(u32 lba, const void *buf, int n) { return proxy.write(&proxy, lba, buf, n) == n ? 0 : -1; }
static u8 *cached(u32 lba)
{
	if (lba == sec_no) return sec_buf;
	sec_no = 0xFFFFFFFF;
	if (rd(lba, sec_buf, 1)) return 0;
	sec_no = lba;
	return sec_buf;
}
static u32 u16at(const u8 *p) { return p[0] | p[1] << 8; }
static u32 u32at(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 next_clus(u32 c)              /* 0 = end */
{
	u8 *b = cached(fat_lba + (c >> 7));
	u32 v;
	if (!b) return 0;
	v = u32at(b + (c & 127) * 4);
	if (!exfat) v &= 0x0FFFFFFF;
	return v >= 2 && v < n_clus + 2 ? v : 0;
}
static u32 clus_lba(u32 c) { return pfs ? c : data_lba + (c - 2) * spc; }

static int boot_sector(u32 lba)
{
	u8 *b = cached(lba);
	if (!b || u16at(b + 510) != 0xAA55) return 0;
	part = lba;
	if (!memcmp(b + 3, "EXFAT   ", 8)) {
		if (b[108] != 9) return 0;
		exfat = 1;
		fat_lba = lba + u32at(b + 80);
		data_lba = lba + u32at(b + 88);
		n_clus = u32at(b + 92);
		root_clus = u32at(b + 96);
		spc = 1u << b[109];
		return 1;
	}
	if (!memcmp(b + 82, "FAT32", 5) && u16at(b + 11) == 512 && b[13]) {
		exfat = 0;
		spc = b[13];
		fat_lba = lba + u16at(b + 14);
		data_lba = fat_lba + b[16] * u32at(b + 36);
		n_clus = (u32at(b + 32) - (data_lba - lba)) / spc;
		root_clus = u32at(b + 44);
		return 1;
	}
	return 0;
}
static int mount(void)
{
	u32 starts[4];
	u8 *b;
	int i;
	if (real->sectorSize != 512) return 0;
	if (boot_sector(0)) return 1;
	b = cached(0);
	if (!b || u16at(b + 510) != 0xAA55) return 0;
	for (i = 0; i < 4; i++) starts[i] = b[446 + 16 * i + 4] ? u32at(b + 446 + 16 * i + 8) : 0;
	for (i = 0; i < 4; i++) if (starts[i] && boot_sector(starts[i])) return 1;
	return 0;
}

/* ---- the PS2's own format ------------------------------------------------- */
constexpr int MAX_PARTS = 65;            /* a main partition and what was added to it */
static u32 parts[MAX_PARTS], apa_next;
static u32 n_parts;
static bool called_mods;                 /* the partition's name is mods or +mods */
static int same(const char *a, const char *b, int n);

/* The next partition with a PFS file system. Returns 0 at the end. */
static int next_pfs(void)
{
	u32 at, i, zone;
	u8 *b;
	while ((at = apa_next) != 0xFFFFFFFF) {
		b = cached(at);
		if (!b || memcmp(b + 4, "APA", 4)) { apa_next = 0xFFFFFFFF; return 0; }
		apa_next = u32at(b + 8) ? u32at(b + 8) : 0xFFFFFFFF;      /* the last one points to the first */
		if (u16at(b + 72) != 0x0100 || (u16at(b + 74) & 1)) continue;
		if (partition[0] && strncmp((char *)b + 16, partition, 32)) continue;
		called_mods = same((char *)b + 16 + (b[16] == '+'), "mods", 4);
		parts[0] = u32at(b + 64);
		n_parts = u32at(b + 76) + 1;
		if (n_parts > MAX_PARTS) continue;
		b = cached(at + 1);
		if (!b) continue;
		for (i = 1; i < n_parts; i++) parts[i] = u32at(b + 8 * (i - 1));
		b = cached(parts[0] + 8192);
		if (!b || memcmp(b, "\0SFP", 4)) continue;
		zone = u32at(b + 16);
		if (zone < 1024 || zone > 0x20000 || (zone & (zone - 1)) || u16at(b + 36) >= n_parts) continue;
		spc = zone / 512;
		root_clus = parts[u16at(b + 36)] + u32at(b + 32) * spc;
		pfs = 1;
		return 1;
	}
	return 0;
}
/* The sector where zone idx of a file begins, 0 if there is none. in_a_row: how many follow. */
static u32 pfs_zone(u32 inode, u32 idx, u32 *in_a_row)
{
	u32 i, last = 114, sub, count, number;
	u8 *b;
	for (;;) {
		for (i = 1; i < last; i++) {             /* the first entry is the inode itself */
			b = cached(inode + (40 + 8 * i) / 512);
			if (!b) return 0;
			b += (40 + 8 * i) & 511;
			number = u32at(b); sub = u16at(b + 4); count = u16at(b + 6);
			if (!count || sub >= n_parts) return 0;
			if (idx < count) { *in_a_row = count - idx; return parts[sub] + (number + idx) * spc; }
			idx -= count;
		}
		b = cached(inode);                       /* the list goes on elsewhere */
		if (!b) return 0;
		number = u32at(b + 16); sub = u16at(b + 20); count = u16at(b + 22);
		if (!count || sub >= n_parts) return 0;
		inode = parts[sub] + number * spc;
		last = 123;
	}
}
static u32 pfs_size(u32 inode)
{
	u8 *b = cached(inode + 1);               /* byte 984, 64 bits */
	return !b || u32at(b + 476) ? 0 : u32at(b + 472);
}

/* ---- names --------------------------------------------------------------- */
static u32 low(u32 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
constexpr u32 H0 = 0x811C9DC5;
static u32 mix(u32 h, u32 c) { return (h ^ (low(c) & 0xff)) * 0x01000193u; }
/* Same hash for "/A//B.BIN", "./a/b.bin" and "A\B.BIN". */
static u32 hash_path(const char *p)
{
	u32 h = H0;
	int fresh = 1;                   /* at the start of a path element */
	while (*p) {
		if (*p == '/' || *p == '\\') { fresh = 1; p++; continue; }
		if (fresh && *p == '.' && (!p[1] || p[1] == '/' || p[1] == '\\')) { p++; continue; }
		if (fresh && h != H0) h = mix(h, '/');
		fresh = 0;
		h = mix(h, (u8)*p++);
	}
	return h;
}

/* ---- directories ---------------------------------------------------------- */
struct Dir { u32 clus, lba, left, contig, pos, size, zone; };
static void dir_open(Dir *d, u32 clus, u32 contig, u32 size)
{
	d->clus = clus; d->lba = clus_lba(clus); d->left = spc; d->contig = contig; d->pos = 0; d->zone = UNKNOWN;
	d->size = pfs ? pfs_size(clus) : contig ? size : 0xFFFFFFFF;
}
static u8 *dir_next(Dir *d)
{
	u8 *b;
	if (d->pos >= d->size) return 0;
	if (d->pos && !(d->pos & 511)) {
		if (--d->left) d->lba++;
		else {
			d->clus = d->contig ? d->clus + 1 : next_clus(d->clus);
			if (!d->clus) return 0;
			d->lba = clus_lba(d->clus); d->left = spc;
		}
	}
	b = cached(d->lba);
	if (!b) return 0;
	b += d->pos & 511;
	d->pos += 32;
	return b;
}
/* One entry with its long name. name gets low bytes only; other characters
 * become '?', which no host: path contains. */
struct Item { char name[256]; u32 clus, size, contig, filled; int is_dir; };
static int pfs_item(Dir *d, Item *it)
{
	u32 run, length, inode, sub, n;
	u8 *b;
	while (d->pos < d->size) {
		n = (d->pos >> 9) / spc;
		if (n != d->zone) { d->lba = pfs_zone(d->clus, n, &run); d->zone = n; }      /* reads another sector: not for every name */
		b = d->lba ? cached(d->lba + (d->pos >> 9) % spc) : 0;
		if (!b) return 0;
		b += d->pos & 511;
		inode = u32at(b); sub = b[4]; n = b[5]; length = u16at(b + 6);
		if ((length & 0xFFF) < 8) return 0;
		d->pos += length & 0xFFF;
		if (!n || sub >= n_parts || n + 8 > (length & 0xFFF)) continue;
		memcpy(it->name, b + 8, n);
		it->name[n] = 0;
		if (it->name[0] == '.' && (n == 1 || (n == 2 && it->name[1] == '.'))) continue;
		it->is_dir = length >> 12 == 1;
		if (!it->is_dir && length >> 12 != 2) continue;       /* a link or the like */
		it->clus = parts[sub] + inode * spc;
		it->contig = 0;
		it->size = it->is_dir ? 0 : UNKNOWN;
		return 1;
	}
	return 0;
}
static int dir_item(Dir *d, Item *it)
{
	if (pfs) return pfs_item(d, it);
	u8 *e;
	int i, n = 0, lfn = 0;
	while ((e = dir_next(d))) {
		if (exfat) {
			int more, len;
			if (!e[0]) return 0;
			if (e[0] != 0x85) continue;
			more = e[1]; it->is_dir = (e[4] >> 4) & 1;
			e = dir_next(d);
			if (!e || e[0] != 0xC0) continue;
			it->contig = (e[1] >> 1) & 1; len = e[3];
			it->clus = u32at(e + 20); it->size = u32at(e + 28) ? 0 : u32at(e + 24);   /* over 4 GB: not for us */
			it->filled = u32at(e + 8);
			for (n = 0, more--; more > 0; more--) {
				e = dir_next(d);
				if (!e) return 0;
				if (e[0] != 0xC1) continue;
				for (i = 0; i < 15 && n < len; i++) it->name[n++] = e[3 + 2 * i] ? '?' : e[2 + 2 * i];
			}
			it->name[n] = 0;
			return 1;
		}
		if (!e[0]) return 0;
		if (e[0] == 0xE5) { lfn = 0; continue; }
		if (e[11] == 0x0F) {
			static const u8 at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
			int k = ((e[0] & 31) - 1) * 13;
			if (k < 0 || k > 234) continue;
			if (e[0] & 0x40) { lfn = 1; it->name[k + 13] = 0; }
			for (i = 0; i < 13; i++) it->name[k + i] = e[at[i] + 1] ? (u16at(e + at[i]) == 0xFFFF ? 0 : '?') : e[at[i]];
			continue;
		}
		if ((e[11] & 8) || e[0] == '.') { lfn = 0; continue; }
		if (!lfn) {
			for (n = i = 0; i < 8 && e[i] != ' '; i++) it->name[n++] = e[i];
			if (e[8] != ' ') { it->name[n++] = '.'; for (i = 8; i < 11 && e[i] != ' '; i++) it->name[n++] = e[i]; }
			it->name[n] = 0;
		}
		it->is_dir = (e[11] >> 4) & 1; it->contig = 0;
		it->clus = u16at(e + 26) | u16at(e + 20) << 16; it->size = u32at(e + 28);
		return 1;
	}
	return 0;
}
static Item item;
static Dir stack[MAX_DEPTH];
static u32 hashes[MAX_DEPTH];
constexpr char overlay_name[] = "overlay.vfs";
static int half_empty;                   /* exFAT knows that not all of the container was ever written */
static int walk(u32 clus, u32 contig, u32 size, Ent *out)
{
	int sp = 0, n = 0, i;
	u32 h;
	dir_open(&stack[0], clus, contig, size); hashes[0] = H0;
	while (sp >= 0) {
		if (!dir_item(&stack[sp], &item)) { sp--; continue; }
		h = hashes[sp];
		if (h != H0) h = mix(h, '/');
		for (i = 0; item.name[i]; i++) h = mix(h, (u8)item.name[i]);
		if (item.is_dir) {
			if (sp + 1 < MAX_DEPTH && item.clus >= 2) { sp++; dir_open(&stack[sp], item.clus, item.contig, item.size); hashes[sp] = h; }
			continue;
		}
		if (n == MAX_FILES) return n;
		if (exfat && !pfs && item.filled < item.size && h == hash_path(overlay_name)) half_empty = 1;
		if (out) {
			for (i = 0; i < n; i++) if (out[i].hash == h) clash = 1;
			out[n].hash = h; out[n].clus = item.clus; out[n].size = item.size; out[n].contig = item.contig;
		}
		n++;
	}
	return n;
}
static int same(const char *a, const char *b, int n)
{
	while (n--) if (low((u8)*a++) != low((u8)*b++)) return 0;
	return !*a;
}
/* "Contiguous" according to the FAT saves following the chain later. */
static void check_chains(void)
{
	int i;
	for (i = 0; i < n_ents; i++) {
		u32 c = ents[i].clus, k = ents[i].size ? (ents[i].size - 1) / (spc * 512) : 0;
		if (ents[i].contig || c < 2 || k > 4096) continue;
		while (k && next_clus(c) == c + 1) { c++; k--; }
		if (!k) ents[i].contig = 1;
	}
}
static int find_root(char *p, u32 *clus, u32 *contig, u32 *size)
{
	Dir d;
	int n, found;
	*clus = root_clus; *contig = *size = 0;
	while (*p) {
		while (*p == '/') p++;
		for (n = 0; p[n] && p[n] != '/'; n++) ;
		if (!n) break;
		dir_open(&d, *clus, *contig, *size);
		for (found = 0; !found && dir_item(&d, &item); ) found = item.is_dir && same(item.name, p, n);
		if (!found) return 0;
		*clus = item.clus; *contig = item.contig; *size = item.size;
		p += n;
	}
	return 1;
}

/* ---- open files ------------------------------------------------------- */
using irxme::vfs::File;
struct Fd { Ent *e; File *file; u32 pos, clus, idx, run; bool used, writing, append, changed; };
static Fd fds[MAX_OPEN];
static u8 bounce[512] __attribute__((aligned(16)));

/* What belongs to a file of the drive: its cluster number idx, */
static u32 locate(Fd *f, u32 idx)
{
	if (pfs) {                               /* clus: where the piece from idx on begins, run: its length */
		if (idx < f->idx || idx - f->idx >= f->run) { f->clus = pfs_zone(f->e->clus, idx, &f->run); f->idx = idx; if (!f->clus) f->run = 0; }
		return f->clus ? f->clus + (idx - f->idx) * spc : 0;
	}
	if (f->e->contig) return f->e->clus + idx;
	if (idx < f->idx || !f->clus) { f->clus = f->e->clus; f->idx = 0; }
	while (f->idx < idx) { f->clus = next_clus(f->clus); if (!f->clus) return 0; f->idx++; }
	return f->clus;
}
/* and where its sector sec is. Returns how many follow in a row, want at most, 0 if there is none. */
static u32 place(Fd *f, u32 sec, u32 want, u32 *lba)
{
	u32 c = locate(f, sec / spc), in = sec % spc, n = want;
	if (!c) return 0;
	*lba = clus_lba(c) + in;
	if (n > CHUNK) n = CHUNK;
	if (pfs) { c = (f->run - (sec / spc - f->idx)) * spc - in; if (n > c) n = c; }
	else if (!f->e->contig && n > spc - in) n = spc - in;
	return n;
}
static int read_below(Fd *f, u8 *dst, int len)
{
	int done = 0;
	if (f->pos >= f->e->size) return 0;
	if ((u32)len > f->e->size - f->pos) len = f->e->size - f->pos;
	while (done < len) {
		u32 off = f->pos & 511, lba, n;
		if (!off && len - done >= 512 && !((u32)(dst + done) & 3)) {
			n = place(f, f->pos >> 9, (len - done) >> 9, &lba);
			if (!n || rd(lba, dst + done, n)) break;
			n <<= 9;
		} else {
			if (!place(f, f->pos >> 9, 1, &lba) || rd(lba, bounce, 1)) break;
			n = 512 - off;
			if (n > (u32)(len - done)) n = len - done;
			memcpy(dst + done, bounce + off, n);
		}
		done += n; f->pos += n;
	}
	return done || !len ? done : -5;
}

/* ---- the container laid over the folder ----------------------------------- */
struct Drive {                           /* its sectors, wherever they are on the drive */
	Fd at;
	bool move(u32 sec, u8 *p, u32 n, bool writing)
	{
		for (u32 lba, k; n; n -= k, sec += k, p += k * 512) {
			if (sec + n > at.e->size / 512 || !(k = place(&at, sec, n, &lba))) return false;
			if (writing ? wr(lba, p, k) : rd(lba, p, k)) return false;
		}
		return true;
	}
	bool read(u32 sec, void *p, u32 n) { return move(sec, (u8 *)p, n, false); }
	bool write(u32 sec, const void *p, u32 n) { return move(sec, (u8 *)p, n, true); }
	bool flush() { proxy.flush(&proxy); return real != 0; }
};
static Drive drive;
struct Overlay {
	irxme::vfs::Table table;
	irxme::vfs::Vfs<Drive> fs;
};
static Overlay *over;
static bool empty;                       /* nothing in it yet: no memory is spent on it until something is written */
static Ent *below(const char *name)
{
	u32 h = hash_path(name);
	for (int i = 0; i < n_ents; i++) if (ents[i].hash == h) return &ents[i];
	return 0;
}
/* PFS keeps a file's size next to the file. Looking there for all of them took a hard disk so long with 1000 files
 * that the game went on without mods, so it's done when a file is opened. */
static u32 size_of(Ent *e)
{
	if (e->size == UNKNOWN && pfs) e->size = pfs_size(e->clus);
	return e->size;
}
static void open_overlay(void)
{
	int st;
	empty = false;
	CpuSuspendIntr(&st);
	Overlay *o = (Overlay *)AllocSysMemory(0, sizeof(Overlay), 0);
	CpuResumeIntr(st);
	if (!o) { printf("[irxmefs] no memory for %s\n", overlay_name); return; }
	new (&o->fs) irxme::vfs::Vfs<Drive>{ drive, o->table };
	st = o->fs.mount(drive.at.e->size / 512);
	if (!st) { over = o; return; }
	printf("[irxmefs] %s can't be used (%d), make a new one\n", overlay_name, st);
	CpuSuspendIntr(&st); FreeSysMemory(o); CpuResumeIntr(st);
}
static bool can_write(void) { if (empty) open_overlay(); return over != 0; }
static void start_overlay(void)
{
	Ent *e = below(overlay_name);
	u32 sec = 0, lba, n;
	int st;
	if (!e) return;
	drive.at.e = e;
	size_of(e);
	while (sec < e->size / 512 && (n = place(&drive.at, sec, CHUNK, &lba))) sec += n;
	if (half_empty || sec < e->size / 512) { printf("[irxmefs] %s was not copied completely, nothing can be written\n", overlay_name); return; }
	open_overlay();
	if (!over) return;
	printf("[irxmefs] changes go to %s, %d KB free\n", overlay_name, (int)(over->fs.room() / 1024));
	for (auto &f : over->table.files) if (f.flags) return;
	empty = true;
	CpuSuspendIntr(&st); FreeSysMemory(over); CpuResumeIntr(st);
	over = 0;
}
/* This file is about to go away. Who still has it open sees an empty one. */
static void detach(const File *file, const Fd *except)
{
	for (auto &f : fds) if (f.used && file && f.file == file && &f != except) f.file = 0;
}
static int copy_up(Ent *e, File *to)
{
	static Fd from;
	int n, r;
	from = {}; from.e = e;
	while ((n = read_below(&from, bounce, sizeof(bounce))) > 0) {
		r = over->fs.write(*to, to->size, bounce, n);
		if (r != n) return r < 0 ? r : irxme::vfs::FULL;
	}
	return n < 0 ? n : to->size == e->size ? 0 : -5;
}

/* ---- the "host" device --------------------------------------------------- */
#ifndef OWN_DISK
/* The system keeps its list of memory blocks in pages of 256 bytes, for 31 blocks each, and never gives one back. When the
 * list grew while Neutrino's image took up the lower memory, that page stays in the middle of all that is free afterwards.
 * Ratchet & Clank from the hard disk with mods on USB then couldn't get its sound memory and stopped, with 200 KB to spare.
 * So such a page moves to the bottom, once the image is gone. Nothing happens if the list isn't exactly as expected. */
static void tidy_block_list(void)
{
	auto usual = [](sysmem_alloc_table_t *t) {
		for (int n = 0; t; t = t->m_next) {
			if (++n > 16) return false;
			for (int i = 0; i < 30; i++) if (t->m_blkarray[i].m_next != &t->m_blkarray[i + 1]) return false;
			if (t->m_blkarray[30].m_next != (t->m_next ? t->m_next->m_blkarray : 0)) return false;
		}
		return true;
	};
	int st;
	CpuSuspendIntr(&st);
	sysmem_alloc_table_t *first = GetSysmemInternalData()->m_alloclist;
	if (first && usual(first)) for (sysmem_alloc_table_t *t = first; t->m_next; t = t->m_next) {
		sysmem_alloc_table_t *from = t->m_next, *to = (sysmem_alloc_table_t *)AllocSysMemory(0, sizeof(*from), 0);
		if (!to) break;
		if (to > from) { FreeSysMemory(to); continue; }      /* it lies low enough */
		*to = *from;
		for (int i = 0; i < 30; i++) to->m_blkarray[i].m_next = &to->m_blkarray[i + 1];
		t->m_blkarray[30].m_next = to->m_blkarray;
		t->m_next = to;
		FreeSysMemory(from);
	}
	CpuResumeIntr(st);
}
#endif
static int fs_start(void)
{
	u32 clus, contig = 0, size = 0;
	int n, i, st, found = 0;
#ifndef OWN_DISK
	tidy_block_list();
	for (i = 0; !real && i < 500; i++) DelayThread(10000);     /* the drive needs a moment */
#endif
	if (!real) { printf("[irxmefs] no drive\n"); return -1; }
	if (mount()) found = find_root(root, &clus, &contig, &size);
	else {
		char start[] = "/mods/";
		for (i = 0; i < 6 && low((u8)root[i]) == (u8)start[i]; i++) ;
		const bool in_mods = i == 6;
		for (n = 0; !found && next_pfs(); n++) {
			found = find_root(root, &clus, &contig, &size);
			if (!found && in_mods && called_mods) found = find_root(root + 5, &clus, &contig, &size);
		}
		if (!n) { printf("[irxmefs] %s%d: no FAT32, exFAT or PS2 partition with 512-byte sectors\n", real->name, real->devNr); return -1; }
	}
	if (!found) { printf("[irxmefs] folder %s not found\n", root); return -1; }
	n = walk(clus, contig, size, 0);
	if (n) {
		CpuSuspendIntr(&st);
		ents = (Ent *)AllocSysMemory(0, n * sizeof(Ent), 0);
		CpuResumeIntr(st);
		if (!ents) { printf("[irxmefs] no memory for %d files\n", n); return -1; }
		n_ents = walk(clus, contig, size, ents);
		if (!pfs) check_chains();
	}
	start_overlay();
	printf("[irxmefs] %s%d %s, host: is %s, %d files%s%s\n", real->name, real->devNr, pfs ? "PFS" : exfat ? "exFAT" : "FAT32", root, n_ents,
	       n == MAX_FILES ? " (limit reached, some are missing)" : "", clash ? " (two names clash!)" : "");
	return 1;
}

/* ---- the "host" device --------------------------------------------------- */
static int open_file(const char *name, int flags, Fd *f)
{
	File *file = over ? over->fs.find(name) : 0;
	Ent *e = file ? 0 : below(name);
	int r;
	if (file && file->flags & irxme::vfs::HIDDEN) file = 0;
	if (e && e == drive.at.e) return -13;
	if (e) size_of(e);
	*f = {};
	f->e = e; f->file = file;
	if (!(flags & 2)) return flags & (O_CREAT | O_TRUNC) ? -22 : file || e ? 0 : -2;
	if (!can_write()) return -30;
	if (!file && !e && !(flags & O_CREAT)) return -2;
	if ((file || e) && (flags & O_CREAT) && (flags & O_EXCL)) return -17;
	f->writing = true; f->append = flags & O_APPEND;
	if (file && !(flags & O_TRUNC)) return over->fs.usable ? 0 : -30;
	if ((r = over->fs.create(name, file))) return r;
	if (e && !(flags & O_TRUNC) && (r = copy_up(e, file))) { over->fs.drop(*file); return r; }
	f->e = 0; f->file = file; f->changed = true;
	return 0;
}
static int h_open(iop_file_t *f, const char *name, int flags)
{
	int r = -24;
	WaitSema(fs_sema);
	if (!state) state = fs_start();
	for (auto &x : fds) {
		if (x.used) continue;
		r = open_file(name, flags, &x);
		x.used = !r;
		f->privdata = &x;
		break;
	}
	SignalSema(fs_sema);
	return r;
}
static int h_close(iop_file_t *f)
{
	Fd *x = (Fd *)f->privdata;
	int r = 0;
	WaitSema(fs_sema);
	if (x->writing && x->file && x->changed) {
		if (File *old = over->fs.find(x->file->name); old != x->file) detach(old, x);
		r = over->fs.finish(*x->file);
	}
	x->used = false;
	SignalSema(fs_sema);
	return r;
}
static int h_read(iop_file_t *f, void *p, int n)
{
	Fd *x = (Fd *)f->privdata;
	int r = 0;
	if (n < 0) return -22;
	WaitSema(fs_sema);
	if (x->file) { r = over->fs.read(*x->file, x->pos, p, n); if (r > 0) x->pos += r; }
	else if (x->e) r = read_below(x, (u8 *)p, n);
	SignalSema(fs_sema);
	return r;
}
static int h_write(iop_file_t *f, void *p, int n)
{
	Fd *x = (Fd *)f->privdata;
	int r = -9;
	if (n < 0) return -22;
	WaitSema(fs_sema);
	if (x->writing && x->file) {
		if (x->append || x->pos > x->file->size) x->pos = x->file->size;
		r = over->fs.write(*x->file, x->pos, p, n);
		x->changed = true;
		if (r > 0) x->pos += r;
	}
	SignalSema(fs_sema);
	return r;
}
static int h_lseek(iop_file_t *f, int off, int whence)
{
	Fd *x = (Fd *)f->privdata;
	u32 size = x->file ? x->file->size : x->e ? x->e->size : 0;
	int p = whence == 0 ? off : whence == 1 ? (int)x->pos + off : (int)size + off;
	if (p < 0) return -22;
	if ((u32)p > size) p = size;
	x->pos = p;
	return p;
}
static int h_remove(iop_file_t *f, const char *name)
{
	int r = -30;
	(void)f;
	WaitSema(fs_sema);
	if (!state) state = fs_start();
	if (can_write()) {
		Ent *e = below(name);
		if (e && e == drive.at.e) r = -13;
		else { detach(over->fs.find(name), 0); r = over->fs.remove(name, e); }
	}
	SignalSema(fs_sema);
	return r;
}
/* Folders exist as soon as a file is in them. */
static int h_mkdir(iop_file_t *f, const char *name) { (void)f; (void)name; return over || empty ? 0 : -30; }
template <int Result, class... A> static int always(A...) { return Result; }
static iop_device_ops_t ops = {
	.init = always<0>, .deinit = always<0>, .format = always<-48>, .open = h_open, .close = h_close, .read = h_read,
	.write = h_write, .lseek = h_lseek, .ioctl = always<-48>, .remove = h_remove, .mkdir = h_mkdir,
	.rmdir = h_mkdir, .dopen = always<-48>, .dclose = always<-48>, .dread = always<-48>, .getstat = always<-48>,
	.chstat = always<-48> };
static iop_device_t dev = { "host", IOP_DT_FS, 1, "Files next to the game", &ops };

/* ---- start --------------------------------------------------------------- */
#ifdef OWN_DISK
/* A library without functions, only to tell discfs that it isn't needed. */
static struct { u32 magic, next; u16 version, mode; char name[8]; u32 end[2]; } sign = { 0x41C00000, 0, 0x101, 0, { 'h', 'd', 'd', 'f', 's' }, {} };
extern "C" int _start(int argc, char *argv[])
{
	irxme::clean_start("hddfs");
	static block_device disk;
	iop_sema_t s;
	ata_devinfo_t *info = sceAtaInit(0);
	if (!info || !info->exists || info->has_packet) { printf("[hddfs] no hard disk\n"); return MODULE_NO_RESIDENT_END; }
	if (argc > 1) strncpy(root + 1, argv[1], sizeof(root) - 2);
	disk.name = (char *)"ata"; disk.sectorSize = 512;
	disk.read = ata_read; disk.write = ata_write; disk.flush = ata_flush;
	s.attr = 1; s.option = 0; s.initial = 1; s.max = 1;
	io_sema = CreateSema(&s);
	fs_sema = CreateSema(&s);
	proxy = disk;
	proxy.read = p_read; proxy.write = p_write; proxy.flush = p_flush;
	real = &disk;
	state = fs_start();
	if (state != 1) {
		DeleteSema(io_sema); DeleteSema(fs_sema);
		return MODULE_NO_RESIDENT_END;
	}
	DelDrv("host");
	AddDrv(&dev);
	RegisterLibraryEntries((irx_export_table *)&sign);
	return MODULE_RESIDENT_END;
}
#else
/* Library tables are linked in a list: next, caller, version+flags, name[8],
 * then the functions. */
static u32 *find_library(const char *name)
{
	u32 *l;
	for (l = *(u32 **)GetLoadcoreInternalData(); l; l = (u32 *)*l)
		if (!memcmp(l + 3, name, 8)) return l;
	return 0;
}
extern "C" int _start(int argc, char *argv[])
{
	irxme::clean_start("irxmefs");
	iop_sema_t s;
	u32 *lib = find_library("bdm\0\0\0\0\0");
	int i, st;
	for (i = 1; i < argc; i++)
		if (!strncmp(argv[i], "root=", 5)) strncpy(root, argv[i] + 5, sizeof(root) - 1);
		else if (!strncmp(argv[i], "drive=", 6)) strncpy(drive_name, argv[i] + 6, sizeof(drive_name) - 1);
		else if (!strncmp(argv[i], "partition=", 10)) strncpy(partition, argv[i] + 10, sizeof(partition) - 1);
	if (!lib) { printf("[irxmefs] Neutrino's storage driver isn't loaded, check the load order\n"); return MODULE_NO_RESIDENT_END; }
	s.attr = 1; s.option = 0; s.initial = 1; s.max = 1;
	io_sema = CreateSema(&s);
	fs_sema = CreateSema(&s);
	CpuSuspendIntr(&st);
	next_connect = (void (*)(block_device *))lib[5 + 4]; next_disconnect = (void (*)(block_device *))lib[5 + 5];
	lib[5 + 4] = (u32)on_connect; lib[5 + 5] = (u32)on_disconnect;
	CpuResumeIntr(st);
	DelDrv("host");
	AddDrv(&dev);
	return MODULE_RESIDENT_END;
}
#endif
