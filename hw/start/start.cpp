// Starts Neutrino with the options from a text file, because file managers such as
// uLaunchELF can't pass any. "2-self-test.elf" reads "2-self-test.txt" next to it,
// one option per line, and starts "neutrino/neutrino.elf" in the same folder.
#include <cstring>
#include <debug.h>
#include <elf-loader.h>
#include <fcntl.h>
#include <kernel.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <unistd.h>

static char self[256], file[300], text[2048];

[[noreturn]] static void stop(const char *what, const char *detail)
{
	init_scr();
	scr_printf("\n\n   PS2-IRX-ME starter\n\n   %s\n   %s\n\n   Take a photo of this, then switch the console off.\n", what, detail);
	SleepThread();
	for (;;) ;
}

int main(int argc, char **argv)
{
	SifInitRpc(0);
	sbv_patch_disable_prefix_check();                       // or the kernel only loads from disc and memory card
	if (argc < 1 || !argv[0] || strlen(argv[0]) >= sizeof(self)) stop("The file manager didn't say where I am.", "Try another one.");
	strcpy(self, argv[0]);
	for (char *c = self; *c; c++) if (*c == '\\') *c = '/';
	char *name = strrchr(self, '/');
	name = name ? name + 1 : strchr(self, ':') ? strchr(self, ':') + 1 : self;
	char *dot = strrchr(name, '.');
	int folder = name - self, stem = dot ? dot - self : strlen(self);

	memcpy(file, self, stem);
	strcpy(file + stem, ".txt");
	int fd = open(file, O_RDONLY);
	if (fd < 0) stop("This file is missing or can't be read:", file);
	int n = read(fd, text, sizeof(text) - 1);
	close(fd);
	text[n > 0 ? n : 0] = 0;

	static char *options[16];
	int count = 0;
	for (char *line = strtok(text, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
		while (*line == ' ' || *line == '\t') line++;
		for (char *e = line + strlen(line); e > line && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
		if (*line == '-' && count < 16) options[count++] = line;  // anything else is a comment
	}
	if (!count) stop("There are no options in this file:", file);

	memcpy(file, self, folder);
	strcpy(file + folder, "neutrino/neutrino.elf");
	fd = open(file, O_RDONLY);
	if (fd < 0) stop("This file is missing or can't be read:", file);
	close(fd);
	LoadELFFromFile(file, count, options);
	stop("This file could not be started:", file);
}
