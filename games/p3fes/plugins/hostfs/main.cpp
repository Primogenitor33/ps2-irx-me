// HostFS for Persona 3 FES. Port of the "HostFS" pnach patch by TGE.
//
// Whenever the game opens a file through the CRI file system or loads an IOP
// module, look for a replacement on host: and hand the game that path
// instead. All decisions are made here on the IOP; only the hooks are on
// the EE. Everything that isn't specific to this game is in lib/hostfs.hpp.
//
// Layout next to the ISO, identical to the pnach version:
//   VOL -> DATA/<dir>/   BTL -> BTL/<dir>/   BGM -> BGM/<dir>/
//   ENV -> ENV/<dir>/    CDV -> ./<dir>/     IOP modules -> <disc path>
#include <hostfs.hpp>
#include <p3fes/p3fes.hpp>
using namespace irxme;

static struct Device {
	char name[4];
	const char *root;
	char directory[256];
} devices[] = { { "VOL", "DATA", "" }, { "BTL", "BTL", "" }, { "BGM", "BGM", "" }, { "ENV", "ENV", "" }, { "CDV", ".", "" } };
static Device &VOL = devices[0], &BTL = devices[1];

static Device *device_of(const char *path)
{
	for (Device &d : devices)
		if (!strncmp(path, d.name, 3)) return &d;
	return nullptr;
}

static void redirect(Context &ctx, u32 dirlist)
{
	char name[256];
	if (read_string(name, ctx.r[A0], sizeof(name)) <= 0) return;
	if (!strcmp(name, "CDV:data.cvm") || !strcmp(name, "CDV:/data.cvm")) return;
	Device *device = device_of(name);
	if (!device) return;

	const char *directory = device->directory;
	if (dirlist == p3f::dirlist_SOUND) directory = "/SOUND";
	else if (dirlist) {
		if (hostfs::verbose) printf("[HostFs] unhandled dirlist %x for %s\n", (int)dirlist, name);
		return;
	}
	const char *colon = strchr(name, ':');
	hostfs::Path path;
	path << device->root << directory << "/" << (colon ? colon + 1 : name);
	if (path.exists(name)) path.replace(ctx, A0);
}
static void on_open(Context &ctx) { redirect(ctx, ctx.r[A1]); }
static void on_name(Context &ctx) { redirect(ctx, 0); }

// The game selects a directory per device: "BTL:/FOO".
static void on_set_directory(Context &ctx)
{
	char path[256];
	if (read_string(path, ctx.r[A0], sizeof(path)) <= 0) return;
	Device *device = device_of(path);
	const char *colon = strchr(path, ':');
	if (!device || !colon) return;
	strcpy(device->directory, colon + 1);
	if (device == &VOL) strcpy(BTL.directory, colon + 1);   // as the original does
	if (hostfs::verbose > 1) printf("[HostFs] set dir %s\n", path);
}

// After CRI start-up, register its HOST device so "host:" names work.
static void after_fs_init(Context &ctx)
{
	static u32 name;
	u32 result = ctx.r[V0];
	if (!name) {
		name = alloc(16);
		if (!name || write(name, "HOST", 5)) return;
	}
	call(p3f::cvFsAddDev, name, p3f::hostGetInterface, 0);
	ctx.r[V0] = result;
}

IRXME_PLUGIN("irxme_hostfs", 1, 0)
{
	hostfs::arguments(argc, argv);
	bool ok = hook(p3f::cvFsInit, nullptr, after_fs_init) >= 0;
	ok &= hook(p3f::fsSetDir, on_set_directory) >= 0;
	ok &= hook(p3f::cvFsOpen, on_open) >= 0;
	for (u32 by_name : { p3f::cvFsByName_005566D0, p3f::cvFsByName_00556790, p3f::cvFsByName_00556BE8, p3f::cvFsByName_00557050 })
		ok &= hook(by_name, on_name) >= 0;
	ok &= hostfs::hook_modules() >= 0;
	if (!ok) printf("[HostFs] some hooks failed, replacements may be incomplete\n");
	// Stay loaded even then: hooks that did install point into this module.
	return MODULE_RESIDENT_END;
}
