/*
 * HostFS for Persona 3 FES. Port of the "HostFS" pnach patch by TGE.
 *
 * Whenever the game opens a file through the CRI file system or loads an IOP
 * module, look for a replacement on host: and hand the game that path
 * instead. All decisions are made here on the IOP; only the hooks are on
 * the EE. Everything that isn't specific to this game is in lib/hostfs.c.
 *
 * Layout next to the ISO, identical to the pnach version:
 *   VOL -> DATA/<dir>/   BTL -> BTL/<dir>/   BGM -> BGM/<dir>/
 *   ENV -> ENV/<dir>/    CDV -> ./<dir>/     IOP modules -> <disc path>
 */
#include <loadcore.h>
#include <stdio.h>
#include <sysclib.h>
#include <hostfs.h>
#include <p3fes.h>

IRX_ID("irxme_hostfs", 1, 0);

enum { VOL, BTL, BGM, ENV, CDV, N_DEV };
static const char *const dev_name[N_DEV] = { "VOL", "BTL", "BGM", "ENV", "CDV" };
static const char *const root_dir[N_DEV] = { "DATA", "BTL", "BGM", "ENV", "." };
static const char *const excluded[] = { "CDV:data.cvm", "CDV:/data.cvm" };
static char cur_dir[N_DEV][HOSTFS_PATH];

static int device_of(const char *path)
{
	int i;
	for (i = 0; i < N_DEV; i++)
		if (!strncmp(path, dev_name[i], 3)) return i;
	return -1;
}
/* Build the host path for a CRI file name; 1 if a replacement exists. */
static int resolve(const char *name, u32 dirlist, char *out)
{
	const char *dir, *file;
	unsigned int i;
	int dev;

	for (i = 0; i < sizeof(excluded) / sizeof(excluded[0]); i++)
		if (!strcmp(name, excluded[i])) return 0;
	dev = device_of(name);
	if (dev < 0) return 0;

	if (!dirlist) dir = cur_dir[dev];
	else if (dirlist == P3F_dirlist_SOUND) dir = "/SOUND";
	else {
		if (hostfs_verbose) printf("[HostFs] unhandled dirlist %x for %s\n", (int)dirlist, name);
		return 0;
	}
	file = strchr(name, ':');
	file = file ? file + 1 : name;

	hostfs_begin(out);
	return hostfs_append(out, root_dir[dev]) && hostfs_append(out, dir) && hostfs_append(out, "/") &&
	       hostfs_append(out, file) && hostfs_find(name, out);
}
static void redirect(IrxmeCtx *ctx, u32 dirlist)
{
	char name[HOSTFS_PATH], out[HOSTFS_PATH];
	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) > 0 && resolve(name, dirlist, out))
		hostfs_redirect(ctx, IRXME_A0, out);
}
static void on_open(IrxmeCtx *ctx) { redirect(ctx, ctx->r[IRXME_A1]); }
static void on_name(IrxmeCtx *ctx) { redirect(ctx, 0); }

/* The game selects a directory per device: "BTL:/FOO". */
static void on_set_dir(IrxmeCtx *ctx)
{
	char path[HOSTFS_PATH], *dir;
	int dev;
	if (irxme_read_str(path, ctx->r[IRXME_A0], sizeof(path)) <= 0) return;
	dev = device_of(path);
	dir = strchr(path, ':');
	if (dev < 0 || !dir) return;
	strcpy(cur_dir[dev], dir + 1);
	if (dev == VOL) strcpy(cur_dir[BTL], dir + 1); /* as the original does */
	if (hostfs_verbose > 1) printf("[HostFs] set dir %s\n", path);
}

/* After CRI start-up, register its HOST device so "host:" names work. */
static void on_fs_init(IrxmeCtx *ctx)
{
	static u32 name;
	u32 v0 = ctx->r[IRXME_V0];
	if (!name) {
		name = irxme_alloc(16);
		if (!name || irxme_write(name, "HOST", 5)) return;
	}
	irxme_call(P3F_cvFsAddDev, name, P3F_hostGetInterface, 0, 0);
	ctx->r[IRXME_V0] = v0;
}

int _start(int argc, char *argv[])
{
	hostfs_args(argc, argv);
	if (irxme_hook(P3F_cvFsInit, 0, on_fs_init, 0) < 0 ||
	    irxme_hook(P3F_fsSetDir, on_set_dir, 0, 0) < 0 ||
	    irxme_hook(P3F_cvFsOpen, on_open, 0, 0) < 0 ||
	    irxme_hook(P3F_cvFsByName_005566D0, on_name, 0, 0) < 0 ||
	    irxme_hook(P3F_cvFsByName_00556790, on_name, 0, 0) < 0 ||
	    irxme_hook(P3F_cvFsByName_00556BE8, on_name, 0, 0) < 0 ||
	    irxme_hook(P3F_cvFsByName_00557050, on_name, 0, 0) < 0 ||
	    hostfs_hook_modules() < 0)
		printf("[HostFs] some hooks failed, replacements may be incomplete\n");
	/* Stay loaded even then: hooks that did install point into this module. */
	return MODULE_RESIDENT_END;
}
