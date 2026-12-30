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
 * Read only. FAT32 and exFAT, MBR or no partition table. The folder given with
 * root= is read once and kept as a list of name hashes, so that looking for a
 * file that isn't there costs no disk access.
 */
#define IRXME_ANY_GAME
#include <irxme.hpp>
extern "C" {
#include <intrman.h>
#include <ioman.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
#include <thsemap.h>
#include <bdm.h>
}

IRX_ID("irxmefs", 1, 0);

constexpr int MAX_FILES = 1024, MAX_OPEN = 8, MAX_DEPTH = 8;
constexpr u32 CHUNK = 32;            // sectors per transfer, so the game gets its turn

struct Ent { u32 hash, clus, size, contig; };
static Ent *ents;
static int n_ents, clash, state;     /* state: 0 not read yet, 1 ready, -1 failed */
static char root[64] = "/";

/* ---- the device, shared with Neutrino ----------------------------------- */
static struct block_device *real, proxy;
static int io_sema, fs_sema;
static void (*next_connect)(struct block_device *);
static void (*next_disconnect)(struct block_device *);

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
static int p_stop(struct block_device *bd) { int r = 0; (void)bd; WaitSema(io_sema); if (real) r = real->stop(real); SignalSema(io_sema); return r; }

static void on_connect(struct block_device *bd)
{
	if (real || bd->parNr) { next_connect(bd); return; }
	proxy = *bd;
	proxy.read = p_read; proxy.write = p_write; proxy.flush = p_flush; proxy.stop = p_stop;
	real = bd;
	next_connect(&proxy);
}
static void on_disconnect(struct block_device *bd)
{
	if (bd != real) { next_disconnect(bd); return; }
	next_disconnect(&proxy);
	WaitSema(io_sema); real = 0; SignalSema(io_sema);
}

/* ---- sectors and clusters ------------------------------------------------ */
static u32 fat_lba, data_lba, spc, n_clus, root_clus, part;
static int exfat;
static u8 sec_buf[512] __attribute__((aligned(16)));
static u32 sec_no = 0xFFFFFFFF;

static int rd(u32 lba, void *buf, int n) { return proxy.read(&proxy, lba, buf, n) == n ? 0 : -1; }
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
static u32 clus_lba(u32 c) { return data_lba + (c - 2) * spc; }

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
struct Dir { u32 clus, lba, left, contig, pos, size; };
static void dir_open(Dir *d, u32 clus, u32 contig, u32 size)
{
	d->clus = clus; d->lba = clus_lba(clus); d->left = spc; d->contig = contig; d->pos = 0;
	d->size = contig ? size : 0xFFFFFFFF;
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
struct Item { char name[256]; u32 clus, size, contig; int is_dir; };
static int dir_item(Dir *d, Item *it)
{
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
static int fs_start(void)
{
	Dir d;
	char *p = root;
	u32 clus, contig = 0, size = 0;
	int n, i, st, found;
	for (i = 0; !real && i < 500; i++) DelayThread(10000);     /* the drive needs a moment */
	if (!real) { printf("[irxmefs] no drive\n"); return -1; }
	if (!mount()) { printf("[irxmefs] %s%d: no FAT32 or exFAT with 512-byte sectors\n", real->name, real->devNr); return -1; }
	clus = root_clus;
	while (*p) {
		while (*p == '/') p++;
		for (n = 0; p[n] && p[n] != '/'; n++) ;
		if (!n) break;
		dir_open(&d, clus, contig, size);
		for (found = 0; !found && dir_item(&d, &item); ) found = item.is_dir && same(item.name, p, n);
		if (!found) { printf("[irxmefs] folder %s not found\n", root); return -1; }
		clus = item.clus; contig = item.contig; size = item.size;
		p += n;
	}
	n = walk(clus, contig, size, 0);
	if (n) {
		CpuSuspendIntr(&st);
		ents = (Ent *)AllocSysMemory(0, n * sizeof(Ent), 0);
		CpuResumeIntr(st);
		if (!ents) { printf("[irxmefs] no memory for %d files\n", n); return -1; }
		n_ents = walk(clus, contig, size, ents);
		check_chains();
	}
	printf("[irxmefs] %s%d %s, host: is %s, %d files%s%s\n", real->name, real->devNr, exfat ? "exFAT" : "FAT32", root, n_ents,
	       n == MAX_FILES ? " (limit reached, some are missing)" : "", clash ? " (two names clash!)" : "");
	return 1;
}

/* ---- the "host" device --------------------------------------------------- */
static struct Fd { Ent *e; u32 pos, clus, idx; } fds[MAX_OPEN];
static u8 bounce[512] __attribute__((aligned(16)));

static u32 locate(struct Fd *f, u32 idx)
{
	if (f->e->contig) return f->e->clus + idx;
	if (idx < f->idx || !f->clus) { f->clus = f->e->clus; f->idx = 0; }
	while (f->idx < idx) { f->clus = next_clus(f->clus); if (!f->clus) return 0; f->idx++; }
	return f->clus;
}
static int do_read(struct Fd *f, u8 *dst, int len)
{
	int done = 0;
	if (len < 0) return -22;
	if (f->pos >= f->e->size) return 0;
	if ((u32)len > f->e->size - f->pos) len = f->e->size - f->pos;
	while (done < len) {
		u32 sec = f->pos >> 9, off = f->pos & 511, in = sec % spc, c, lba, n;
		c = locate(f, sec / spc);
		if (!c) break;
		lba = clus_lba(c) + in;
		if (!off && len - done >= 512 && !((u32)(dst + done) & 3)) {
			n = (len - done) >> 9;
			if (n > CHUNK) n = CHUNK;
			if (!f->e->contig && n > spc - in) n = spc - in;
			if (rd(lba, dst + done, n)) break;
			n <<= 9;
		} else {
			if (rd(lba, bounce, 1)) break;
			n = 512 - off;
			if (n > (u32)(len - done)) n = len - done;
			memcpy(dst + done, bounce + off, n);
		}
		done += n; f->pos += n;
	}
	return done || !len ? done : -5;
}
static int h_open(iop_file_t *f, const char *name, int flags)
{
	u32 h = hash_path(name);
	int i, k, r = -2;
	if (flags & (O_WRONLY | O_CREAT | O_TRUNC)) return -30;
	WaitSema(fs_sema);
	if (!state) state = fs_start();
	for (i = 0; i < n_ents; i++) {
		if (ents[i].hash != h) continue;
		for (k = 0, r = -24; k < MAX_OPEN; k++)
			if (!fds[k].e) {
				fds[k].e = &ents[i]; fds[k].pos = fds[k].clus = fds[k].idx = 0;
				f->privdata = &fds[k]; r = 0;
				break;
			}
		break;
	}
	SignalSema(fs_sema);
	return r;
}
static int h_close(iop_file_t *f) { ((Fd *)f->privdata)->e = 0; return 0; }
static int h_read(iop_file_t *f, void *p, int n)
{
	int r;
	WaitSema(fs_sema);
	r = do_read((Fd *)f->privdata, (u8 *)p, n);
	SignalSema(fs_sema);
	return r;
}
static int h_lseek(iop_file_t *f, int off, int whence)
{
	Fd *x = (Fd *)f->privdata;
	int p = whence == 0 ? off : whence == 1 ? (int)x->pos + off : (int)x->e->size + off;
	if (p < 0) return -22;
	if ((u32)p > x->e->size) p = x->e->size;
	x->pos = p;
	return p;
}
template <int Result, class... A> static int always(A...) { return Result; }
static iop_device_ops_t ops = {
	.init = always<0>, .deinit = always<0>, .format = always<-48>, .open = h_open, .close = h_close, .read = h_read,
	.write = always<-48>, .lseek = h_lseek, .ioctl = always<-48>, .remove = always<-48>, .mkdir = always<-48>,
	.rmdir = always<-48>, .dopen = always<-48>, .dclose = always<-48>, .dread = always<-48>, .getstat = always<-48>,
	.chstat = always<-48> };
static iop_device_t dev = { "host", IOP_DT_FS, 1, "Files next to the game", &ops };

/* ---- start --------------------------------------------------------------- */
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
	iop_sema_t s;
	u32 *lib = find_library("bdm\0\0\0\0\0");
	int i, st;
	for (i = 1; i < argc; i++)
		if (!strncmp(argv[i], "root=", 5) && strlen(argv[i]) < sizeof(root) + 5) strcpy(root, argv[i] + 5);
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
