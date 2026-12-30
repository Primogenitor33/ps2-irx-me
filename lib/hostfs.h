/* The parts of file replacement that are the same in every game. A game's own
 * hostfs plugin adds hooks for the functions its files are opened with. */
#ifndef IRXME_HOSTFS_H
#define IRXME_HOSTFS_H
#include <irxme.h>
#define HOSTFS_PATH 256

extern int hostfs_verbose;                       /* 1 = "-v", 2 = "-vv" */
/* Understands -v, -vv and root=DIR (look in host:DIR/ instead of host:). */
void hostfs_args(int argc, char *argv[]);
/* Put a path together. append returns 0 when it gets too long. */
void hostfs_begin(char *out);
int  hostfs_append(char *out, const char *s);
/* Turns \ into /, logs, and returns 1 if the file exists. name is the game's. */
int  hostfs_find(const char *name, char *out);
/* Hand the hooked function another path in argument register reg. */
void hostfs_redirect(IrxmeCtx *ctx, int reg, const char *out);
/* Replace IOP modules: "cdrom0:\IRX\FOO.IRX;1" -> "host:IRX/FOO.IRX" */
int  hostfs_hook_modules(void);
#endif
