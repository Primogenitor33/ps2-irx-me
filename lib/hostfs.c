#include <ioman.h>
#include <stdio.h>
#include <sysclib.h>
#include "hostfs.h"

int hostfs_verbose;
static const char *root = "";

void hostfs_args(int argc, char *argv[])
{
	int i;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v")) hostfs_verbose = 1;
		if (!strcmp(argv[i], "-vv")) hostfs_verbose = 2;
		if (!strncmp(argv[i], "root=", 5) && strlen(argv[i]) < 64) root = argv[i] + 5;
	}
}
void hostfs_begin(char *out)
{
	strcpy(out, "host:");
	if (*root) { strcat(out, root); strcat(out, "/"); }
}
int hostfs_append(char *out, const char *s)
{
	if (strlen(out) + strlen(s) >= HOSTFS_PATH) return 0;
	strcat(out, s);
	return 1;
}
static int exists(const char *path)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0) return 0;
	close(fd);
	return 1;
}
int hostfs_find(const char *name, char *out)
{
	char *d;
	int hit;
	for (d = out; *d; d++) if (*d == '\\') *d = '/';
	hit = exists(out);
	if (hostfs_verbose > 1 || (hostfs_verbose && hit))
		printf("[HostFs] %s -> %s%s\n", name, out, hit ? "" : " (not found)");
	return hit;
}
void hostfs_redirect(IrxmeCtx *ctx, int reg, const char *out)
{
	u32 ee = irxme_ctx_str(ctx, out);
	if (ee) ctx->r[reg] = ee;
}
static void on_load_module(IrxmeCtx *ctx)
{
	char name[HOSTFS_PATH], out[HOSTFS_PATH], *s, *e;
	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) <= 0) return;
	if (!strncmp(name, "host", 4)) return;
	if ((e = strchr(name, ';'))) *e = 0;
	s = strchr(name, ':');
	s = s ? s + 1 : name;
	while (*s == '\\' || *s == '/') s++;
	hostfs_begin(out);
	if (*s && hostfs_append(out, s) && hostfs_find(name, out)) hostfs_redirect(ctx, IRXME_A0, out);
}
int hostfs_hook_modules(void)
{
	return irxme_hook(IRXME_LOAD_MODULE_HOOK, on_load_module, 0, 0);
}
