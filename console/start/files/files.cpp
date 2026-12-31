// The device "irxme:". Neutrino takes its settings only from files, and it can't be told the
// folder of the mods. So the starter gives it this device as its folder: one file,
// config/irxme-start.toml, is the text the starter made from irxme.cfg. Everything else comes
// from the real folder. Gone as soon as Neutrino restarts the I/O processor.
#define IRXME_ANY_GAME
#include <irxme.hpp>
extern "C" {
#include <ioman.h>
#include <sysclib.h>
}

IRX_ID("irxmefiles", 1, 0);

// Filled in by the starter before it loads this module.
static struct { char mark[16], folder[256], text[1024]; } from_starter = { "IRXME-START-KIT", "", "" };

static int size() { return strlen(from_starter.text); }
static bool ours(const char *name)
{
	while (*name == '/' || (*name == '.' && name[1] == '/')) name++;
	return !strcmp(name, "config/irxme-start.toml");
}
// privdata: the position in our text, or -1 - fd of a real file
static int f_open(iop_file_t *f, const char *name, int flags)
{
	static char path[512];
	if (ours(name)) { f->privdata = nullptr; return 0; }
	while (*name == '/') name++;
	if (strlen(from_starter.folder) + strlen(name) >= sizeof(path)) return -2;
	strcpy(path, from_starter.folder);
	strcat(path, name);
	int fd = open(path, flags);
	if (fd < 0) return fd;
	f->privdata = reinterpret_cast<void *>(-1 - fd);
	return 0;
}
static int real(iop_file_t *f) { return -1 - reinterpret_cast<int>(f->privdata); }
static int f_close(iop_file_t *f) { return real(f) >= 0 ? close(real(f)) : 0; }
static int f_read(iop_file_t *f, void *to, int n)
{
	if (real(f) >= 0) return read(real(f), to, n);
	int at = reinterpret_cast<int>(f->privdata);
	if (n > size() - at) n = size() - at;
	memcpy(to, from_starter.text + at, n);
	f->privdata = reinterpret_cast<void *>(at + n);
	return n;
}
static int f_lseek(iop_file_t *f, int offset, int whence)
{
	if (real(f) >= 0) return lseek(real(f), offset, whence);
	int at = (whence == 0 ? 0 : whence == 1 ? reinterpret_cast<int>(f->privdata) : size()) + offset;
	at = at < 0 ? 0 : at > size() ? size() : at;
	f->privdata = reinterpret_cast<void *>(at);
	return at;
}
template <int Result, class... A> static int always(A...) { return Result; }
static iop_device_ops_t ops = {
	.init = always<0>, .deinit = always<0>, .format = always<-48>, .open = f_open, .close = f_close, .read = f_read,
	.write = always<-48>, .lseek = f_lseek, .ioctl = always<-48>, .remove = always<-48>, .mkdir = always<-48>,
	.rmdir = always<-48>, .dopen = always<-48>, .dclose = always<-48>, .dread = always<-48>, .getstat = always<-48>,
	.chstat = always<-48> };
static iop_device_t device = { "irxme", IOP_DT_FS, 1, "Settings for Neutrino", &ops };

// A restart of the I/O processor doesn't stop the USB controller. It goes on writing to where the last driver had its
// memory, once every millisecond, and the next driver can hang because of that. So it is reset before.
static void stop_usb()
{
	volatile u32 *ohci = reinterpret_cast<volatile u32 *>(0xBF801600);
	ohci[5] = 0xFFFFFFFF;                                   // HcInterruptDisable
	ohci[1] = 0;                                            // HcControl
	ohci[2] = 1;                                            // HcCommandStatus: reset
	for (int i = 0; i < 1000 && ohci[2] & 1; i++) *reinterpret_cast<volatile u32 *>(0xBFC00000);
}
// The restart calls the third function of a library that asks for it, first with 1, then with 0.
static void restart(int phase) { if (!phase) stop_usb(); }
static void nothing() {}
static struct { u32 magic; void *next; u16 version, mode; char name[8]; void *functions[5]; } library = {
	0x41C00000, nullptr, 0x0101, 0, { 'i', 'r', 'x', 'm', 'e', 'f', 'i', 'l' },
	{ reinterpret_cast<void *>(nothing), reinterpret_cast<void *>(nothing), reinterpret_cast<void *>(restart), reinterpret_cast<void *>(nothing), nullptr } };

// Has the drive recognised the disc, and is it ready for commands? After switching on, that takes a while.
static bool disc_ready()
{
	volatile u8 *drive = reinterpret_cast<volatile u8 *>(0xBF402000);
	return drive[0x0F] > 4 && (drive[0x05] & 0xC0) == 0x40;      // type: 0 = none, 1 to 4 = still looking
}

extern "C" int _start(int argc, char *argv[])
{
	if (argc > 1 && !strcmp(argv[1], "disc")) return MODULE_NO_RESIDENT_END | (disc_ready() ? 16 : 0);
	if (argc > 1 && !strcmp(argv[1], "stop")) { stop_usb(); return MODULE_NO_RESIDENT_END; }      // right before a restart
	if (AddDrv(&device)) return MODULE_NO_RESIDENT_END;
	auto *exports = reinterpret_cast<irx_export_table *>(&library);
	if (!RegisterLibraryEntries(exports)) library.mode |= 2;      // call it at a restart
	return MODULE_RESIDENT_END;
}
