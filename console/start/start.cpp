// irxme.elf: a menu of the supported games, starts them with mods through Neutrino.
//
//     irxme.elf   irxme.cfg          this program, and what was chosen in its menu
//     neutrino/                      Neutrino with our drivers
//     mods/p3fes/   mods/rac1/       the mods of each game
//     any name.iso                   the games, unless they come from disc or are installed. Found by their program's name
//
// This is also how a mod manager (Aemulus) lays out its files. All of it can be on a USB drive
// or the PS2's hard disk, at the top or in a folder. Games and mods can be on another drive,
// with the same names at the top of it.
#define NEWLIB_PORT_AWARE
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <initializer_list>
#include <fcntl.h>
#include <fileio.h>
#include <fileXio_rpc.h>
#include <hdd-ioctl.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <kernel.h>
#include <libpad.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <unistd.h>
#include <dirent.h>
#include <irxme/vfs.hpp>
#include "look.hpp"

static char self[256], file[300], text[8192];

static u8 files_irx[] __attribute__((aligned(64))) = {
#embed "files.irx"
};
/* The I/O processor as it is after switching on. What the file manager left there may be anything. */
static void clean_start()
{
	int result;
	sbv_patch_enable_lmb();
	SifExecModuleBuffer(files_irx, sizeof(files_irx), 5, "stop", &result);      // the USB controller, see files/files.cpp
	fioExit();
	SifLoadFileExit();
	SifExitIopHeap();
	SifExitRpc();
	while (!SifIopReset("", 0)) ;
	while (!SifIopSync()) ;
	SifInitRpc(0);
	sbv_patch_enable_lmb();
	sbv_patch_disable_prefix_check();                       // or the kernel only loads from disc and memory card
}

static bool controllers_on;
static bool start_controllers()                           // with the drivers in the console, or those that are there already
{
	static u8 pads[2][256] __attribute__((aligned(64)));
	SifLoadModule("rom0:SIO2MAN", 0, nullptr);
	SifLoadModule("rom0:PADMAN", 0, nullptr);
	if (padInit(0) < 0) return false;
	for (int i = 0; i < 2; i++) padPortOpen(i, 0, pads[i]);
	return controllers_on = true;
}
static void stop_controllers()
{
	if (!controllers_on) return;
	for (int i = 0; i < 2; i++) padPortClose(i, 0);
	padEnd();
	controllers_on = false;
}
static int pressed()                                      // waits for a button of either controller, once per press
{
	static int before = 0xFFFF;
	for (int same = 0, last = 0; ; ) {
		int now = 0;
		look::tick();
		for (int i = 0; i < 2; i++) {
			padButtonStatus b;
			int state = padGetState(i, 0);
			if ((state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) && padRead(i, 0, &b)) now |= 0xFFFF ^ b.btns;
		}
		same = now == last ? same + 1 : 0;                  // the first readings can be anything
		last = now;
		if (same < 3) continue;
		int fresh = now & ~before;
		before = now;
		if (fresh) { look::shake(); return fresh; }
	}
}
[[noreturn]] static void leave()
{
	stop_controllers();
	clean_start();                                          // nothing of ours may still be running, the USB controller least of all
	SifExitRpc();
	LoadExecPS2("rom0:OSDSYS", 0, nullptr);
	for (;;) ;
}
/* What goes on before the game starts. */
static void status(const char *title, const char *what, const char *more = "", int done = -1)
{
	look::clear();
	look::place_ps2(look::LARGE, 158, 88, look::WAITING);
	if (title[0]) look::centred(look::BIG, 304, title, look::WHITE);
	look::centred(look::MIDDLE, 334, what, look::accent);
	look::centred(look::SMALL, 360, more, look::GREY);
	if (done >= 0) look::progress(done);
	look::show_all();
}
/* "before name after" in large letters, the name in colour. Lines of more go below it, grey if first or after an empty one. */
[[noreturn]] static void stop(const char *before, const char *name = "", const char *after = "", const char *more = "")
{
	int x = 44, y = 150;
	look::clear();
	look::place_ps2(look::SMALLER, 420, 22, look::IRKED);
	look::flow(look::BIG, x, y, before, look::WHITE);
	look::flow(look::BIG, x, y, name, look::accent);
	look::flow(look::BIG, x, y, after, look::WHITE);
	y += 38;
	for (bool grey = true; *more; y += 26) {
		const int n = strcspn(more, "\n");
		int left = 0;
		for (const char *p = more + n; *p; p++) left += *p == '\n';
		if (left && y + 26 > 366) {                            // no room for all of them
			char rest[24];
			const int n = left + 1;
			strcpy(rest, "and    more"); rest[4] = n > 9 ? '0' + n / 10 % 10 : ' '; rest[5] = '0' + n % 10;
			look::text(look::TEXT, 44, y, rest, look::GREY);
			break;
		}
		look::text(look::TEXT, 44, y, more, grey ? look::GREY : look::WHITE, 552, n);
		grey = !n;
		more += n + (more[n] == '\n');
	}
	look::show_all();
	stop_controllers();
	clean_start();
	const bool works = start_controllers();
	if (works) look::button(44, look::CIRCLE, "PS2 Menu");
	else look::text(look::TEXT, 44, 416, "Switch the PS2 off", look::WHITE);
	look::show_all();
	if (!works) for (;;) look::tick();
	while (!(pressed() & PAD_CIRCLE)) ;
	leave();
}

/* File managers call it "hdd0:+OPL:pfs:/folder/x.elf" or "hdd0:/+OPL/folder/x.elf". Loads the drivers and
 * turns it into "pfs0:/folder/x.elf". Neutrino can read that too, until it restarts the I/O processor. */
alignas(64) static u8 iomanx[] = {
#embed "iomanX.irx"
};
alignas(64) static u8 filexio[] = {
#embed "fileXio.irx"
};
alignas(64) static u8 dev9[] = {
#embed "ps2dev9.irx"
};
alignas(64) static u8 atad[] = {
#embed "ps2atad.irx"
};
alignas(64) static u8 hdd[] = {
#embed "ps2hdd.irx"
};
alignas(64) static u8 pfs[] = {
#embed "ps2fs.irx"
};
alignas(64) static u8 usbd[] = {
#embed "usbd.irx"
};
alignas(64) static u8 bdm[] = {
#embed "bdm.irx"
};
alignas(64) static u8 fatfs[] = {
#embed "bdmfs_fatfs.irx"
};
alignas(64) static u8 usbmass[] = {
#embed "usbmass_bd.irx"
};
alignas(64) static u8 ata_exfat[] = {
#embed "ata_bd.irx"
};
alignas(64) static u8 sio2man[] = {
#embed "sio2man.irx"
};
alignas(64) static u8 mx4sio[] = {
#embed "mx4sio_bd.irx"
};
alignas(64) static u8 ilinkman[] = {
#embed "iLinkman.irx"
};
alignas(64) static u8 ilink[] = {
#embed "IEEE1394_bd.irx"
};
struct Module { u8 *at; int size; };
static bool try_all(std::initializer_list<Module> modules)
{
	for (auto &m : modules) {
		int result = 0;
		if (SifExecModuleBuffer(m.at, m.size, 0, nullptr, &result) < 0 || result == 1) return false;
	}
	return true;
}
static void load_all(std::initializer_list<Module> modules, const char *what) { if (!try_all(modules)) stop("Drivers don't start: ", what); }
#define IRX(name) Module{ name, sizeof(name) }
static bool disk_drivers;                                 // for the hard disk are loaded
static char partition[64];                                // where we are on it
static void open_partition()
{
	clean_start();
	load_all({ IRX(iomanx), IRX(filexio), IRX(dev9), IRX(atad), IRX(hdd), IRX(pfs) }, partition);
	fileXioInit();
	disk_drivers = true;
	if (fileXioMount("pfs0:", partition, FIO_MT_RDONLY) < 0) stop("Can't open HDD partition ", partition + 5);
}
static void open_hard_disk()
{
	static char path[256];
	const char *p = self + 5;
	if (*p == '/') p++;
	int n = strcspn(p, ":/");
	if (n + 6 >= (int)sizeof(partition)) stop("Don't know this path: ", self, "", "Start irxme.elf from another file manager");
	strcpy(partition, "hdd0:");
	strncat(partition, p, n);
	p += n;
	if (*p == ':') p = strchr(p + 1, ':') ? strchr(p + 1, ':') + 1 : p + 1;      // pfs: or pfs0:
	strcpy(path, *p == '/' ? "pfs0:" : "pfs0:/");
	strcat(path, p);

	status("", "Opening HDD", partition + 5);
	open_partition();
	strcpy(self, path);
}
/* The same for a USB drive. What the file manager used to read it is gone after clean_start(). */
static bool usb_open;
static void open_usb_drive()
{
	static char path[256];
	const char *rest = strchr(self, ':');
	status("", "Opening USB");
	clean_start();
	load_all({ IRX(iomanx), IRX(filexio), IRX(usbd), IRX(bdm), IRX(fatfs), IRX(usbmass) }, "USB");
	int fd = -1;
	for (int tries = 0; fd < 0 && tries < 20 * 60; tries++) {       // a drive takes a moment, and may get another number
		look::tick();
		if (tries % 15) continue;
		strcpy(path, "mass0"); path[4] += tries / 15 % 4; strncat(path, rest, sizeof(path) - 6);
		fd = open(path, O_RDONLY);
	}
	if (fd < 0) stop("Not found on USB: ", self);
	close(fd);
	strcpy(self, path);
	usb_open = true;
}
static bool on_usb() { return !strncmp(self, "mass", 4) || !strncmp(self, "usb", 3); }
/* From here on only our own drivers are there, and we can still read from where we are. */
static void own_drivers()
{
	if (on_usb() && !usb_open) open_usb_drive();
	else if (!strncmp(self, "mc", 2)) {
		clean_start();
		SifLoadModule("rom0:SIO2MAN", 0, nullptr);
		SifLoadModule("rom0:MCMAN", 0, nullptr);
		SifLoadModule("rom0:MCSERV", 0, nullptr);
	}
}
static void prepare_menu()
{
	own_drivers();
	if (!start_controllers()) stop("Controllers don't work", "", "", "Without them: add start = p3fes to irxme.cfg");
}
struct Apa { u32 sum, magic, next, before; char id[32], passwords[16]; u32 start, length; u16 type, flags; };
static u8 sector[512] __attribute__((aligned(64)));
static bool read_sector(u32 at) { hddAtaTransfer_t t = { at, 1 }; return fileXioDevctl("hdd0:", HDIOC_READSECTOR, &t, sizeof(t), sector, 512) >= 0; }
static void common_drivers() { if (!usb_open && !disk_drivers) { load_all({ IRX(iomanx), IRX(filexio) }, "Files"); fileXioInit(); } }
static void hard_disk_drivers()
{
	if (disk_drivers) return;
	common_drivers();
	load_all({ IRX(dev9), IRX(atad), IRX(hdd), IRX(pfs) }, "HDD");
	fileXioInit();
	disk_drivers = true;
}
/* Calls f with each partition that isn't just an addition to another one, until it returns true. */
template <class F> static bool each_partition(F f)
{
	hard_disk_drivers();
	u32 at = 0;
	for (int n = 0; n < 4096 && read_sector(at); n++) {
		const Apa apa = *reinterpret_cast<Apa *>(sector);
		if (apa.magic != 0x00415041 || apa.start != at) break;
		if (!(apa.flags & 1) && f(apa)) return true;
		if (!(at = apa.next)) break;
	}
	return false;
}
/* The name of the partition where a game is installed, found by the name of its program such as SLUS_216.21. */
static const char *installed(const char *program)
{
	static char found[33];
	return each_partition([&](const Apa &apa) {
		if (apa.type != 0x1337 || !read_sector(apa.start + 0x808) || *reinterpret_cast<u32 *>(sector) != 0xDEADFEED || !strstr(reinterpret_cast<char *>(sector) + 172, program)) return false;
		memcpy(found, apa.id, 32);
		return true;
	}) ? found : nullptr;
}

/* Calls f with "mass0:" and so on until it returns true. A drive takes a moment to be there. */
template <class F> static bool each_mass_drive(F f)
{
	static char at[] = "mass0:";
	for (int tries = 0; tries < 8 * 60; tries++) {
		look::tick();
		if (tries % 15) continue;
		at[4] = '0' + tries / 15 % 4;
		if (f(at)) return true;
	}
	return false;
}
template <class F> static bool each_usb_drive(F f)
{
	static char at[16];
	if (on_usb()) { at[0] = 0; strncat(at, self, strcspn(self, ":") + 1); return f(at); }
	if (!usb_open) {
		common_drivers();
		load_all({ IRX(usbd), IRX(bdm), IRX(fatfs), IRX(usbmass) }, "USB");
		usb_open = true;
	}
	return each_mass_drive(f);
}
/* Calls f with each drive of the kind ata, mx4sio or ilink until it returns true. These have the same names as USB, and some
 * share hardware with what we use. So they are alone meanwhile, and our own drive may have another number afterwards. */
template <class F> static bool each_other_drive(const char *drive, F f)
{
	const bool card = !strncmp(self, "mc", 2), disk = !strncmp(self, "pfs0:", 5);
	if (!card && !disk && !on_usb()) return false;
	stop_controllers();
	clean_start();
	bool there = try_all({ IRX(iomanx), IRX(filexio) });
	if (!strcasecmp(drive, "ata")) there = there && try_all({ IRX(dev9), IRX(bdm), IRX(fatfs), IRX(ata_exfat) });
	else if (!strcasecmp(drive, "mx4sio")) there = there && try_all({ IRX(sio2man), IRX(bdm), IRX(fatfs), IRX(mx4sio) });
	else if (!strcasecmp(drive, "ilink")) there = there && try_all({ IRX(ilinkman), IRX(bdm), IRX(fatfs), IRX(ilink) });
	else there = false;
	const bool found = there && each_mass_drive(f);
	usb_open = disk_drivers = false;
	if (disk) open_partition();
	else own_drivers();
	return found;
}
/* Is this the image of a disc with this program, such as SLUS_216.21, in its main folder? */
static bool has_program(const char *path, const char *program)
{
	static u8 part[2048] __attribute__((aligned(64)));
	int fd = open(path, O_RDONLY);
	if (fd < 0) return false;
	auto read_at = [&](u32 at) { return at < 0x100000 && lseek(fd, at * 2048, SEEK_SET) == static_cast<int>(at * 2048) && read(fd, part, 2048) == 2048; };
	bool found = false;
	if (read_at(16) && !memcmp(part + 1, "CD001", 5)) {
		u32 at, size;
		memcpy(&at, part + 158, 4); memcpy(&size, part + 166, 4);
		const int l = strlen(program);
		for (u32 n = 0; !found && n * 2048 < size && n < 16 && read_at(at + n); n++)
			for (int i = 0; !found && i + l < 2048; i++) found = !memcmp(part + i, program, l) && part[i + l] == ';';
	}
	close(fd);
	return found;
}
/* The path of a game's image, whatever its name: next to us, at the top, or in the folders that OPL uses. */
static const char *image_on(const char *drive, bool ours, const char *program)
{
	static char folders[4][300] = { "", "/", "/DVD/", "/CD/" }, path[600];
	const char *here = strchr(self, ':'), *end = strrchr(self, '/');
	folders[0][0] = 0;
	if (ours && here && end > here) strncat(folders[0], here + 1, end - here);
	for (auto &in : folders) {
		if (!in[0] || (&in != folders && !strcmp(in, folders[0]))) continue;
		strcpy(path, drive); strcat(path, in);
		const size_t n = strlen(path);
		DIR *d = opendir(path);
		if (!d) continue;
		bool found = false;
		while (dirent *e = found ? nullptr : readdir(d)) {
			const char *dot = strrchr(e->d_name, '.');
			if (!dot || strcasecmp(dot, ".iso") || n + strlen(e->d_name) >= sizeof(path)) continue;
			strcpy(path + n, e->d_name);
			found = has_program(path, program);
		}
		closedir(d);
		if (found) return path + strlen(drive);
	}
	return nullptr;
}
static const char *image_of(const char *program, const char *drive)
{
	const char *found = nullptr;
	if (!strcasecmp(drive, "usb")) {
		each_usb_drive([&](const char *at) { return (found = image_on(at, on_usb(), program)) != nullptr; });
		return found;
	}
	each_other_drive(drive, [&](const char *at) { return (found = image_on(at, false, program)) != nullptr; });
	return found;
}

/* ---- overlay.vfs, where mods save something (irxme/vfs.hpp) ------------------ */
struct Container {
	int fd;
	bool at(u32 sec) { return lseek(fd, sec * 512, SEEK_SET) == static_cast<int>(sec * 512); }
	bool read(u32 sec, void *p, u32 n) { return at(sec) && ::read(fd, p, n * 512) == static_cast<int>(n * 512); }
	bool write(u32 sec, const void *p, u32 n) { return at(sec) && ::write(fd, p, n * 512) == static_cast<int>(n * 512); }
	bool flush() { return true; }
};
enum Overlay { NO_FOLDER, THERE, MISSING, CREATED, FAILED };
static bool in_folder(char *path, int room, const char *drive, const char *root, const char *name)
{
	if (strlen(drive) + strlen(root) + strlen(name) + 3 > (size_t)room) return false;
	strcpy(path, drive);
	for (const char *p = root; *p; ) {                         // step by step: the PS2's own format tells Mods from mods, irxmefs doesn't
		const int n = strcspn(p, "/");
		if (n) {
			strcat(path, "/");
			DIR *d = opendir(path);
			bool found = false;
			while (dirent *e = d && !found ? readdir(d) : nullptr) {
				found = !strncasecmp(e->d_name, p, n) && !e->d_name[n];
				if (found) strcat(path, e->d_name);
			}
			if (d) closedir(d);
			if (!found) return false;
		}
		p += n + (p[n] == '/');
	}
	DIR *d = opendir(path);
	if (!d) return false;
	closedir(d);
	strcat(path, "/"); strcat(path, name);
	return true;
}
/* What is there instead, for the message if the folder of the mods is missing. */
static char searched_in[700];
static void remember(const char *name, const char *top)
{
	if (strlen(searched_in) + strlen(name) + 100 > sizeof(searched_in)) return;
	strcat(searched_in, "\n");
	if (name[strlen(name) - 1] != ':') { strcat(searched_in, name); strcat(searched_in, ": "); }      // mass0: says nothing to a player
	DIR *d = top ? opendir(top) : nullptr;
	if (!d) { strcat(searched_in, "unreadable"); return; }
	int left = 55;
	bool any = false;
	while (dirent *e = readdir(d)) {
		const int n = strlen(e->d_name) + 2;
		if (e->d_name[0] == '.') continue;
		if (n > left) { strcat(searched_in, any ? ", ..." : "..."); any = true; break; }
		if (any) strcat(searched_in, ", ");
		strcat(searched_in, e->d_name);
		left -= n;
		any = true;
	}
	if (!any) strcat(searched_in, "empty");
	closedir(d);
}
static Overlay look_for_overlay(const char *drive, const char *root)
{
	static char path[400];
	if (!in_folder(path, sizeof(path), drive, root, "overlay.vfs")) return NO_FOLDER;
	int fd = open(path, O_RDONLY);
	if (fd < 0) return MISSING;
	// One that was begun but not finished has no header yet. Any other is left alone, damaged or not.
	bool header = false;
	Container c{ fd };
	for (u32 slot = 0; slot < 2; slot++) header = header || !c.read(slot * irxme::vfs::TABLE, sector, 1) || !memcmp(sector, "IRXMEVFS", 8);
	const int size = lseek(fd, 0, SEEK_END);
	close(fd);
	return header && size >= (int)irxme::vfs::SMALLEST ? THERE : MISSING;
}
/* A partition called mods or +mods can have the games' folders at its top too. The same as in irxmefs. */
static const char *without_mods(const char *name, const char *root)
{
	return !strcasecmp(name + (*name == '+'), "mods") && !strncasecmp(root, "/mods/", 6) ? root + 5 : root;
}
static const char *starting = "";                         // the title of the game
static Overlay create_overlay(const char *drive, const char *root)
{
	constexpr u32 SIZE = 1024 * 1024, PART = 64 * 1024;
	static char path[400];
	static u8 zero[PART] __attribute__((aligned(64)));
	static irxme::vfs::Table table __attribute__((aligned(64)));
	if (!in_folder(path, sizeof(path), drive, root, "overlay.vfs")) return NO_FOLDER;
	status(starting, "Making overlay.vfs", "Mods save their data in it", 0);
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0777);
	if (fd < 0) return FAILED;
	bool good = true;
	for (u32 n = 0; good && n < SIZE; n += PART) { good = write(fd, zero, PART) == (int)PART; look::progress((n + PART) * 10 / SIZE); }
	Container c{ fd };
	static irxme::vfs::Vfs<Container> fs{ c, table };
	good = good && !fs.format(SIZE / 512);
	if (close(fd) < 0) good = false;
	return good && look_for_overlay(drive, root) == THERE ? CREATED : FAILED;
}
/* Makes sure that the folder of the mods has one. The file is made while nothing else runs, afterwards only its contents change. */
static bool prepare_overlay(const char *drive, const char *root)
{
	Overlay result = NO_FOLDER;
	bool searched = !strcasecmp(drive, "usb") || !strcasecmp(drive, "hdd");
	auto look = [&](const char *at) {
		static char top[16];
		strcpy(top, ""); strncat(top, at, sizeof(top) - 2); strcat(top, "/");
		if (DIR *d = opendir(top)) { searched = true; closedir(d); }
		result = look_for_overlay(at, root);
		if (result == NO_FOLDER && !strstr(searched_in, at)) if (DIR *d = opendir(top)) { closedir(d); remember(at, top); }
		if (result == MISSING) result = create_overlay(at, root);
		return result != NO_FOLDER;
	};
	if (!strcasecmp(drive, "usb")) each_usb_drive(look);
	else if (!strcasecmp(drive, "hdd")) {
		const bool ours = !strncmp(self, "pfs0:", 5);
		if (ours) fileXioUmount("pfs0:");
		each_partition([&](const Apa &apa) {                  // the first one with this folder, like irxmefs
			if (apa.type != 0x0100) return false;
			static char name[40];
			strcpy(name, "hdd0:"); strncat(name, apa.id, 32);
			const bool system = !strncmp(apa.id, "__", 2);         // these are on every disk
			if (fileXioMount("pfs0:", name, FIO_MT_RDONLY) < 0) { if (!system) remember(name + 5, nullptr); return false; }
			const char *folder = root;
			result = look_for_overlay("pfs0:", folder);
			if (result == NO_FOLDER) result = look_for_overlay("pfs0:", folder = without_mods(name + 5, root));
			if (result == NO_FOLDER && !system) remember(name + 5, "pfs0:/");
			fileXioUmount("pfs0:");
			if (result == MISSING) {
				result = FAILED;
				if (fileXioMount("pfs0:", name, FIO_MT_RDWR) >= 0) { result = create_overlay("pfs0:", folder); fileXioUmount("pfs0:"); }
			}
			return result != NO_FOLDER;
		});
		if (ours && fileXioMount("pfs0:", partition, FIO_MT_RDONLY) < 0) stop("Can't open HDD partition ", partition + 5);
		if (result == NO_FOLDER && !ours) each_other_drive("ata", look);      // not in the PS2's own format
	} else each_other_drive(drive, look);
	if (result == NO_FOLDER) return !searched;                 // if we can't read that drive, Neutrino may still know it better
	if (result != FAILED) return true;
	status(starting, "Can't make overlay.vfs", "Mods can't save. Is the drive full?");
	for (int i = 0; i < 4 * 60; i++) look::tick();
	return true;
}

/* Neutrino's only segment lies near the end of memory, so it can be put in place from here. PS2SDK's LoadELFFromFile() has the I/O processor read
 * the file and has been seen to hang there on a console, with a green screen. A mod manager may bring another version of Neutrino. The one
 * this was built with is checked completely, of others only that they are whole. */
static u32 load(const char *name)
{
	static u8 image[512 * 1024] __attribute__((aligned(64)));
	int fd = open(name, O_RDONLY), n = 0, r = 1;
	if (fd < 0) stop("Can't read ", name);
	while (r > 0 && n < (int)sizeof(image)) {
		r = read(fd, image + n, 16384);
		if (r > 0) n += r;
		look::progress(n >= NEUTRINO_SIZE ? 10 : n / (NEUTRINO_SIZE / 10 + 1));
	}
	close(fd);
	u32 sum = 0;
	for (int i = 0; i < n; i++) sum = (sum << 5 | sum >> 27) ^ image[i];
	struct Header { u8 a[24]; u32 entry, segments, sections, b; u16 c[2], count, section_size, section_count, d; } &h = *reinterpret_cast<Header *>(image);
	struct Segment { u32 type, offset, address, c, in_file, size, d[2]; } *p = reinterpret_cast<Segment *>(image + h.segments);
	bool whole = n > 1024 && n < (int)sizeof(image) && !memcmp(image, "\x7F" "ELF", 4) && h.segments + h.count * sizeof(Segment) <= (u32)n
		&& h.sections + h.section_count * h.section_size <= (u32)n && (n != NEUTRINO_SIZE || sum == NEUTRINO_SUM);
	for (int i = 0; whole && i < h.count; i++) whole = p[i].type != 1 || p[i].offset + p[i].in_file <= (u32)n;
	if (!whole) stop("Damaged file: ", name, "", "Copy it again");
	extern u8 _end[];
	for (int i = 0; i < h.count; i++) {
		if (p[i].type != 1) continue;
		if (p[i].address < reinterpret_cast<u32>(_end) + 0x100000 || p[i].address + p[i].size > 0x01F00000) stop("This Neutrino doesn't fit: ", name, "", "Use the one from the PS2-IRX-ME package");
		memcpy(reinterpret_cast<void *>(p[i].address), image + p[i].offset, p[i].in_file);
		memset(reinterpret_cast<void *>(p[i].address + p[i].in_file), 0, p[i].size - p[i].in_file);
	}
	return h.entry;
}

/* ---- what can be chosen, and irxme.cfg ------------------------------------ */
struct Choice { const char *name, *shown; };
static const Choice game_from[] = { { "disc", "Disc" }, { "usb", "USB" }, { "hdd", "HDD" }, { "ata", "HDD (exFAT)" }, { "mx4sio", "MX4SIO" }, { "ilink", "iLink" } };
static const Choice mods_from[] = { { "usb", "USB" }, { "hdd", "HDD" }, { "mx4sio", "MX4SIO" }, { "ilink", "iLink" }, { "none", "None" } };
static const Choice log_shown[] = { { "log", "15 Seconds" }, { "none", "Off" } };

struct Game {
	const char *id, *title, *program, *small;                         // small: " usb ", drives with a smaller driver for it (tools/savings.cpp)
	u32 accent;                                                       // its colour in the menu, or 0
	char game[200] = "disc", mods[200] = "", screen[16] = "log", memory[16] = "";      // a name from above, or drive:/path
	const char *options[16] = {};                                     // for Neutrino as they are
	int count = 0;
};
static Game games[] = { GAMES };
constexpr int HOW_MANY = sizeof(games) / sizeof(games[0]);
static char direct[16];                                   // start this one without the menu
static int file_size;

static void option(Game &g, const char *a, const char *b = "", const char *c = "")
{
	if (g.count == 16) stop("Too many options in ", file);
	char *o = static_cast<char *>(malloc(strlen(a) + strlen(b) + strlen(c) + 1));
	strcpy(o, a); strcat(o, b); strcat(o, c);
	g.options[g.count++] = o;
}
static void read_settings()
{
	int fd = open(file, O_RDONLY);
	if (fd < 0) return;                                      // then everything is as above
	int n = read(fd, text, sizeof(text) - 1);
	close(fd);
	text[file_size = n > 0 ? n : 0] = 0;
	Game *g = nullptr;
	for (char *line = strtok(text, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
		while (*line == ' ' || *line == '\t' || (*line & 0x80)) line++;              // also skips what Windows puts in front of a text
		for (char *e = line + strlen(line); e > line && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
		if (!*line || *line == '#' || *line == ';') continue;
		if (*line == '-' && g) { option(*g, line); continue; }
		if (char *end = strchr(line, ']'); *line == '[' && end) {
			*end = 0;
			g = nullptr;
			for (auto &x : games) if (!strcasecmp(x.id, line + 1)) g = &x;
			if (!g) stop("Unknown game in irxme.cfg: ", line + 1);
			continue;
		}
		char *value = strchr(line, '='), *to = nullptr;
		size_t room = 0;
		if (value) {
			char *end = value++;
			while (end > line && (end[-1] == ' ' || end[-1] == '\t')) end--;
			*end = 0;
			while (*value == ' ' || *value == '\t') value++;
			if (!strcasecmp(line, "start")) { to = direct; room = sizeof(direct); }
			else if (g && !strcasecmp(line, "game")) { to = g->game; room = sizeof(g->game); }
			else if (g && !strcasecmp(line, "mods")) { to = g->mods; room = sizeof(g->mods); }
			else if (g && !strcasecmp(line, "screen")) { to = g->screen; room = sizeof(g->screen); }
			else if (g && !strcasecmp(line, "memory")) { to = g->memory; room = sizeof(g->memory); }
		}
		if (!to) stop("Unknown line in irxme.cfg: ", line);
		if (strlen(value) >= room || strpbrk(value, "\"\\")) stop("Can't use this in irxme.cfg: ", value);
		strcpy(to, value);
	}
}
/* The file is made if there is none, and grows to a size that has room for everything. After that only its contents change. Returns what went wrong. */
static const char *save_settings()
{
	static const char head[] = "# Settings of irxme.elf, changed in its menu.\r\n";
	if (file_size < 2048) file_size = 2048;
	strcpy(text, head);
	if (direct[0]) { strcat(text, "start = "); strcat(text, direct); strcat(text, "\r\n"); }
	for (auto &g : games) {
		if (strlen(text) + 600 > sizeof(text)) return "Not saved: irxme.cfg is too long";
		strcat(text, "\r\n["); strcat(text, g.id);
		strcat(text, "]\r\ngame = "); strcat(text, g.game);
		strcat(text, "\r\nmods = "); strcat(text, g.mods);
		strcat(text, "\r\nscreen = "); strcat(text, g.screen); strcat(text, "\r\n");
		if (g.memory[0]) { strcat(text, "memory = "); strcat(text, g.memory); strcat(text, "\r\n"); }
		for (int i = 0; i < g.count; i++) { strcat(text, g.options[i]); strcat(text, "\r\n"); }
	}
	int n = strlen(text);
	if (n > file_size) return "Not saved: irxme.cfg is too long";
	for (; n < file_size; n++) text[n] = n % 2 ? '\n' : '\r';
	const bool disk = !strncmp(self, "pfs0:", 5);
	if (disk) { fileXioUmount("pfs0:"); if (fileXioMount("pfs0:", partition, FIO_MT_RDWR) < 0) return "Not saved: can't write to HDD"; }
	int fd = open(file, O_WRONLY | O_CREAT, 0777), done = fd < 0 ? -1 : write(fd, text, file_size);
	if (fd >= 0 && close(fd) < 0) done = -1;
	if (disk) { fileXioUmount("pfs0:"); if (fileXioMount("pfs0:", partition, FIO_MT_RDONLY) < 0) stop("Can't open HDD partition ", partition + 5); }
	return done == file_size ? nullptr : "Not saved, lasts until you leave";
}

/* ---- menu ------------------------------------------------------------------ */
template <int N> static const char *shown_as(const Choice (&list)[N], const char *value)
{
	for (auto &c : list) if (!strcasecmp(c.name, value)) return c.shown;
	return value;                                            // a path from the file
}
template <int N> static void change(const Choice (&list)[N], char *value, int by)
{
	int at = by > 0 ? -1 : 0;
	for (int i = 0; i < N; i++) if (!strcasecmp(list[i].name, value)) at = i;
	strcpy(value, list[(at + by + N) % N].name);
}
static void use_color(const Game &g) { look::accent = g.accent ? g.accent : look::NEUTRAL; }
static const char *places(const Game &g)                  // "Game: Disc   Mods: USB"
{
	static char s[500];
	strcpy(s, "Game: "); strcat(s, shown_as(game_from, g.game));
	strcat(s, "   Mods: "); strcat(s, shown_as(mods_from, g.mods));
	return s;
}
static void settings_menu(Game &g)
{
	for (int at = 0; ; ) {
		const char *names[] = { "Game", "Mods", "Mod Log" }, *values[] = { shown_as(game_from, g.game), shown_as(mods_from, g.mods), shown_as(log_shown, g.screen) };
		look::clear();
		look::place_ps2(look::SMALLER, 418, 218, look::WATCHING);
		look::text(look::BIG, 44, 124, g.title, look::WHITE, 552);
		for (int i = 0; i < 3; i++) {
			const int y = 146 + i * 48;
			const u32 color = i == at ? look::BLACK : look::WHITE;
			if (i == at) {
				look::box(36, y, 372, 42, look::accent, 5);
				for (int s = -1; s <= 1; s += 2) for (int k = -1; k <= 1; k += 2) look::line((s < 0 ? 132 : 390) - s * 5, y + 21 + k * 6, s < 0 ? 132 : 390, y + 21, 3, color);
			}
			look::text(look::MIDDLE, 50, y + 28, names[i], i == at ? color : look::GREY);
			look::text(look::MIDDLE, 150, y + 28, values[i], color, 226);
		}
		look::bubble(440, 164, "Fine. Fiddle.");
		look::button(look::button(44, look::SIDES, "Change"), look::CIRCLE, "Back");
		look::show_all();
		const int b = pressed(), by = b & (PAD_RIGHT | PAD_CROSS) ? 1 : b & PAD_LEFT ? -1 : 0;
		if (b & PAD_DOWN) at = (at + 1) % 3;
		if (b & PAD_UP) at = (at + 2) % 3;
		if (by && at == 0) change(game_from, g.game, by);
		if (by && at == 1) change(mods_from, g.mods, by);
		if (by && at == 2) change(log_shown, g.screen, by);
		if (b & PAD_CIRCLE) return;
	}
}
static Game &menu()
{
	constexpr int ROWS = 3;
	const char *says = "What now?", *problem = nullptr;
	for (int at = 0, top = 0; ; ) {
		if (at < top) top = at;
		if (at >= top + ROWS) top = at - ROWS + 1;
		use_color(games[at]);
		look::clear();
		look::place_ps2(look::NORMAL, 362, 196, look::BORED);
		for (int i = top; i < HOW_MANY && i < top + ROWS; i++) {
			const int y = 112 + (i - top) * 72;
			if (i == at) look::box(36, y, 316, 62, look::accent, 5);
			look::text(look::GAME, 50, y + 27, games[i].title, i == at ? look::BLACK : look::WHITE, 290);
			look::text(look::SMALL, 50, y + 49, places(games[i]), i == at ? look::BLACK : look::GREY, 290);
		}
		look::bubble(420, 140, says);
		if (problem) look::text(look::TEXT, 44, 362, problem, look::accent, 552);
		look::button(look::button(look::button(44, look::CROSS, "Start"), look::SQUARE, "Settings"), look::CIRCLE, "PS2 Menu");
		look::show_all();
		says = "What now?"; problem = nullptr;
		const int b = pressed();
		if (b & PAD_CROSS) return games[at];
		if (b & PAD_CIRCLE) leave();
		if (b & PAD_DOWN) at = (at + 1) % HOW_MANY;
		if (b & PAD_UP) at = (at + HOW_MANY - 1) % HOW_MANY;
		if (b & PAD_SQUARE) {
			char before[3][200];
			strcpy(before[0], games[at].game); strcpy(before[1], games[at].mods); strcpy(before[2], games[at].screen);
			settings_menu(games[at]);
			if (strcmp(before[0], games[at].game) || strcmp(before[1], games[at].mods) || strcmp(before[2], games[at].screen)) {
				problem = save_settings();
				says = problem ? "Oh no." : "Saved.";
			}
		}
	}
}

/* ---- start ------------------------------------------------------------------ */
/* Neutrino's folder becomes the device irxme:, with our text as one more settings file. See files/files.cpp. */
static void give_to_neutrino(const char *folder, const char *settings)
{
	struct Room { char mark[16], folder[256], text[1024]; } *room = nullptr;
	for (unsigned i = 0; i + sizeof(Room) <= sizeof(files_irx) && !room; i++) if (!memcmp(files_irx + i, "IRXME-START-KIT", 16)) room = reinterpret_cast<Room *>(files_irx + i);
	if (!room || strlen(settings) >= sizeof(room->text) || strlen(folder) >= sizeof(room->folder)) stop("Path too long: ", folder);
	strcpy(room->folder, folder);
	strcpy(room->text, settings);
	int result = 0;
	sbv_patch_enable_lmb();
	if (SifExecModuleBuffer(files_irx, sizeof(files_irx), 0, nullptr, &result) < 0 || result == 1) stop("Drivers don't start: ", "PS2-IRX-ME", "", "Start irxme.elf from another file manager");
}
/* Neutrino reads the disc at once and gives up if the drive is still looking at it. After 20 seconds it may try anyway. */
static void wait_for_disc(const Game &g, const char *more)
{
	sbv_patch_enable_lmb();
	for (int i = 0; i < 40; i++) {
		int result = 0;
		if (SifExecModuleBuffer(files_irx, sizeof(files_irx), 5, "disc", &result) < 0 || result & 16) return;
		if (!i) status(g.title, "Waiting for Disc", more, 0);
		look::progress(i / 4);
		for (int k = 0; k < 30; k++) look::tick();
	}
}
static bool file_has(const char *folder, const char *a, const char *b, const char *c, const char *words = nullptr)
{
	static char name[400];
	static u8 part[65536] __attribute__((aligned(64)));
	strcpy(name, folder); strcat(name, a); strcat(name, b); strcat(name, c);
	int fd = open(name, O_RDONLY);
	if (fd < 0) return false;
	int n = words ? read(fd, part, sizeof(part)) : 0;
	close(fd);
	if (!words) return true;
	const int l = strlen(words);
	for (int i = 0; i + l <= n; i++) if (!memcmp(part + i, words, l)) return true;
	return false;
}
/* "usb" -> "usb" and where the file is there; "usb:/a/b" -> the same with this path. Next to us if it is our own drive. */
static const char *split(char *value, const char *a, const char *b)
{
	static char path[2][300];
	static int turn;
	char *p = path[turn ^= 1];
	char *colon = strchr(value, ':');
	if (colon) {
		*colon = 0;
		strcpy(p, colon + 1);
		for (char *c = colon; c > value && c[-1] >= '0' && c[-1] <= '9'; ) *--c = 0;      // usb0:, hdd0:
		if (!strcasecmp(value, "mass")) strcpy(value, "usb");
	} else {
		const char *here = strchr(self, ':'), *end = strrchr(self, '/');
		const bool own = on_usb() ? !strcasecmp(value, "usb") : !strncmp(self, "pfs0:", 5) && !strcasecmp(value, "hdd");
		p[0] = 0;
		if (own && here && end > here) strncat(p, here + 1, end - here);
		else strcpy(p, "/");
		strcat(p, a); strcat(p, b);
	}
	return p;
}

int main(int argc, char **argv)
{
	static char toml[1400], folder[300];
	SifInitRpc(0);
	sbv_patch_disable_prefix_check();                       // or the kernel only loads from disc and memory card
	if (argc < 1 || !argv[0] || strlen(argv[0]) >= sizeof(self)) stop("The file manager gave no path", "", "", "Start irxme.elf from another one");
	strcpy(self, argv[0]);
	for (int i = 1; i < argc; i++) {                         // some split a path at its spaces
		const char *e = strrchr(self, '.');
		if ((e && !strcasecmp(e, ".elf")) || strlen(self) + strlen(argv[i]) + 2 > sizeof(self)) break;
		strcat(self, " "); strcat(self, argv[i]);
	}
	for (char *c = self; *c; c++) if (*c == '\\') *c = '/';
	if (!strncmp(self, "hdd0:", 5)) open_hard_disk();
	else if (on_usb()) {
		int fd = open(self, O_RDONLY);                       // the file manager's driver may still be there
		if (fd >= 0) close(fd); else open_usb_drive();
	}
	auto settings_file = [] {
		strcpy(file, self);
		char *name = strrchr(file, '/');
		name = name ? name + 1 : strchr(file, ':') ? strchr(file, ':') + 1 : file;
		char *dot = strrchr(name, '.');
		strcpy(dot ? dot : name + strlen(name), ".cfg");
	};
	settings_file();
	read_settings();
	for (auto &x : games) if (!x.mods[0]) strcpy(x.mods, !strncmp(self, "pfs0:", 5) ? "hdd" : "usb");      // where we are
	Game *chosen = nullptr;
	for (auto &x : games) if (!strcasecmp(x.id, direct)) chosen = &x;
	if (direct[0] && !chosen) stop("Unknown game in irxme.cfg: start = ", direct);
	if (!chosen) {
		prepare_menu();                                       // self may begin with another device name now
		settings_file();
		chosen = &menu();
	}
	Game &g = *chosen;
	use_color(g);
	starting = g.title;
	static char from[500];
	strcpy(from, places(g));                                 // the paths get cut up below
	auto other_drive = [](const char *from) { return strncasecmp(from, "disc", 4) && strncasecmp(from, "none", 4) && !(on_usb() && (!strncasecmp(from, "usb", 3) || !strncasecmp(from, "mass", 4))); };
	if (other_drive(g.game) || other_drive(g.mods)) own_drivers();      // the file manager's would be in the way of ours
	const char *image = nullptr;
	if (strcasecmp(g.game, "disc") && strcasecmp(g.game, "hdd") && !strchr(g.game, ':')) {
		status(g.title, "Looking for Game", from);
		image = image_of(g.program, g.game);
		if (!image && !strcasecmp(g.game, "usb")) stop("", g.title, " not found on USB", from);
	}
	auto find_folder = [&] {
		strcpy(folder, self);
		char *name = strrchr(folder, '/');
		strcpy(name ? name + 1 : strchr(folder, ':') ? strchr(folder, ':') + 1 : folder, "neutrino/");
	};
	find_folder();
	if (!file_has(folder, "neutrino.elf", "", "")) stop("No Neutrino in ", folder);

	/* Neutrino's name for a drive. Some games get a driver that takes less IOP memory, unless the settings say "memory = normal". */
	auto driver = [&](const char *drive) {
		static char listed[16], small[16];
		strcpy(listed, " "); strncat(listed, drive, 8); strcat(listed, " ");
		for (char *c = listed; *c; c++) *c |= 0x20;
		if (!strstr(g.small, listed) || !strcasecmp(g.memory, "normal")) return drive;
		strcpy(small, ""); strncat(small, listed + 1, strlen(listed) - 2); strcat(small, "-small");
		return file_has(folder, "config/bsd-", small, ".toml") ? static_cast<const char *>(small) : drive;
	};

	/* The game */
	const bool disc = !strcasecmp(g.game, "disc"), mods = strcasecmp(g.mods, "none");
	const char *game_drive = "", *where = "disc";
	if (!disc) {
		const bool named = strchr(g.game, ':');
		where = split(g.game, g.id, ".iso");
		if (image) where = image;                              // if not, Neutrino may still know that drive better than we do
		game_drive = !strcasecmp(g.game, "hdd") ? "ata" : g.game;
		const char *e = strrchr(where, '.');
		if (!strcasecmp(g.game, "hdd") && !(named && e && !strcasecmp(e, ".iso"))) {
			if (!named) {
				status(g.title, "Looking for Game", from);
				where = installed(g.program);
				if (!where) stop("", g.title, " not found on HDD", from);
			}
			option(g, "-bsdfs=hdl");
			option(g, "-dvd=hdl:", where);
		} else {
			const char *p = where;
			while (*p == '/') p++;
			option(g, "-dvd=", game_drive, ":");
			option(g, g.options[--g.count], p);
		}
		option(g, "-bsd=", driver(game_drive));
	}
	stop_controllers();

	status(g.title, mods ? "Looking for Mods" : "Starting", from);

	/* The mods */
	const char *start = folder, *root = "";
	if (mods) {
		root = split(g.mods, "mods/", g.id);
		const char *mods_drive = !strcasecmp(g.mods, "hdd") ? "ata" : g.mods;
		const bool test = !strcasecmp(g.screen, "test"), log = !strcasecmp(g.screen, "log"), other = !disc && strcasecmp(game_drive, mods_drive);
		if (test) strcpy(strrchr(const_cast<char *>(root), '/') + 1, "irxme-test");
		if (!prepare_overlay(g.mods, root)) {
			static char more[1300];
			strcpy(more, from);
			if (searched_in[0]) { strcat(more, "\n\nFound on "); strcat(more, shown_as(mods_from, g.mods)); strcat(more, searched_in); }
			stop("No Mods in ", root, "", more);
		}
		find_folder();                                         // our drive may have another number now
		if (!file_has(folder, "config/irxme-", g.id, ".toml")) stop("No files for ", g.title, " in the folder neutrino", "Copy it again");
		strcpy(toml, "name = \"PS2-IRX-ME\"\ndepends = [\"irxme-"); strcat(toml, g.id); strcat(toml, disc ? "-disc\"" : "\"");
		if (other) {                                           // on another drive than the game
			if (strcasecmp(mods_drive, "ata") && strcasecmp(mods_drive, "usb")) stop("Mods have to be on USB or HDD", "", "", from);
			if (!file_has(folder, "modules/irxmefs.irx", "", "", "drive=")) stop("Too old: ", "neutrino/modules/irxmefs.irx", "", "Update PS2-IRX-ME in your mod manager");
			if (!strcasecmp(mods_drive, "ata")) strcat(toml, ", \"dev9-hide\"");
			strcat(toml, ", \"bsd-"); strcat(toml, driver(mods_drive)); strcat(toml, "\"");
		}
		strcat(toml, "]\n[[module]]\nfile = \"irxmefs.irx\"\nload_order = 11\nargs = [\"root="); strcat(toml, *root == '/' ? "" : "/"); strcat(toml, root); strcat(toml, "\"");
		if (other) { strcat(toml, ", \"drive="); strcat(toml, mods_drive); strcat(toml, "\""); }
		strcat(toml, "]\nenv = [\"EE\"]\n");
		if ((test || log) && file_has(folder, "modules/irxme-screen-", g.id, ".irx")) {
			strcat(toml, "[[module]]\nfile = \"irxme-screen-"); strcat(toml, g.id); strcat(toml, ".irx\"\nload_order = 33\nargs = [\"wait=20\"");
			if (log) strcat(toml, ", \"log\"");
			strcat(toml, "]\nenv = [\"EE\"]\n");
		}
		if (disc) option(g, "-bsd=", driver(mods_drive));
		option(g, "-cfg=irxme-start");
		start = "irxme:/";
	} else if (disc) stop("Disc without mods: start it from the PS2 menu");

	if (disc) wait_for_disc(g, from);
	status(g.title, "Starting", from, 0);
	strcpy(file, folder); strcat(file, "neutrino.elf");
	u32 entry = load(file);
	if (mods) give_to_neutrino(folder, toml);
	static char *arguments[17];
	strcpy(text, start); strcat(text, "neutrino.elf");
	arguments[0] = text;
	for (int i = 0; i < g.count; i++) arguments[i + 1] = const_cast<char *>(g.options[i]);
	SifLoadFileExit();
	SifExitIopHeap();
	SifExitRpc();
	FlushCache(0);
	FlushCache(2);
	ExecPS2(reinterpret_cast<void *>(entry), nullptr, g.count + 1, arguments);
	for (;;) ;
}
