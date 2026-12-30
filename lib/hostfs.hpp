// The parts of file replacement that are the same in every game. A game's own
// hostfs plugin adds hooks for the functions its files are opened with.
#pragma once
#include <irxme.hpp>
extern "C" {
#include <ioman.h>
#include <sysclib.h>
}

namespace hostfs {

inline int verbose;                     // 1 = "-v", 2 = "-vv"
inline const char *root = "";

// Understands -v, -vv and root=DIR (look in host:DIR/ instead of host:).
inline void arguments(int argc, char *argv[])
{
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v")) verbose = 1;
		if (!strcmp(argv[i], "-vv")) verbose = 2;
		if (!strncmp(argv[i], "root=", 5) && strlen(argv[i]) < 64) root = argv[i] + 5;
	}
}

class Path {
	char text[256];
	bool fits = true;
public:
	Path()
	{
		strcpy(text, "host:");
		if (*root) *this << root << "/";
	}
	const char *c_str() const { return text; }
	Path &operator<<(const char *s)
	{
		if (strlen(text) + strlen(s) < sizeof(text)) strcat(text, s);
		else fits = false;
		return *this;
	}
	// Turns \ into /, logs, and tells whether the file exists. name is the game's.
	bool exists(const char *name)
	{
		if (!fits) return false;
		for (char *d = text; *d; d++) if (*d == '\\') *d = '/';
		int fd = open(text, O_RDONLY);
		if (fd >= 0) close(fd);
		if (verbose > 1 || (verbose && fd >= 0))
			printf("[HostFs] %s -> %s%s\n", name, text, fd >= 0 ? "" : " (not found)");
		return fd >= 0;
	}
	// Hand the hooked function this path in one of its argument registers.
	void replace(irxme::Context &ctx, irxme::Register reg) const
	{
		if (u32 ee = irxme::temporary_string(ctx, text)) ctx.r[reg] = ee;
	}
};

// "cdrom0:\IRX\FOO.IRX;1" -> "host:IRX/FOO.IRX"
inline void before_load_module(irxme::Context &ctx)
{
	char name[256];
	if (irxme::read_string(name, ctx.r[irxme::A0], sizeof(name)) <= 0 || !strncmp(name, "host", 4)) return;
	if (char *version = strchr(name, ';')) *version = 0;
	const char *s = strchr(name, ':');
	s = s ? s + 1 : name;
	while (*s == '\\' || *s == '/') s++;
	Path path;
	if (*s && (path << s).exists(name)) path.replace(ctx, irxme::A0);
}
inline int hook_modules()
{
	if (!irxme::game.load_module_hook) return irxme::ERR_ARG;     // modules without names
	return irxme::hook(irxme::game.load_module_hook, before_load_module);
}

} // namespace hostfs
