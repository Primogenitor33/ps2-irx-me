/*
 * The part that irxmefs, hddfs and discfs have in common: the device "host:", and the container
 * "overlay.vfs" that is laid over the folder with the mods. What is written, changed or deleted goes in
 * there (include/irxme/vfs.hpp).
 *
 * Included in the middle of a driver. It needs from there: DRIVER, its name. Ent with hash and size, ents and
 * n_ents. Fd, fds, bounce and read_below(). Drive with the file it is in as at.e, and drive. size_of() and whole(), which
 * looks if the container can be used and says why not. hash_path(), state and fs_sema.
 */
#pragma once

inline void *operator new(__SIZE_TYPE__, void *p) { return p; }
static int fs_start(void);

/* ---- the container laid over the folder ----------------------------------- */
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
static void open_overlay(void)
{
	int st;
	empty = false;
	CpuSuspendIntr(&st);
	Overlay *o = (Overlay *)AllocSysMemory(0, sizeof(Overlay), 0);
	CpuResumeIntr(st);
	if (!o) { printf("[" DRIVER "] no memory for %s\n", overlay_name); return; }
	new (&o->fs) irxme::vfs::Vfs<Drive>{ drive, o->table };
	st = o->fs.mount(drive.at.e->size / 512);
	if (!st) { over = o; return; }
	printf("[" DRIVER "] %s can't be used (%d), make a new one\n", overlay_name, st);
	CpuSuspendIntr(&st); FreeSysMemory(o); CpuResumeIntr(st);
}
static bool can_write(void) { if (empty) open_overlay(); return over != 0; }
static void start_overlay(void)
{
	Ent *e = below(overlay_name);
	int st;
	if (!e) return;
	drive.at.e = e;
	if (!whole(e)) return;
	open_overlay();
	if (!over) return;
	printf("[" DRIVER "] changes go to %s, %d KB free\n", overlay_name, (int)(over->fs.room() / 1024));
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
