// Starts Neutrino with the options from a text file, because file managers such as
// uLaunchELF can't pass any. "2-self-test.elf" reads "2-self-test.txt" next to it,
// one option per line, and starts "neutrino/neutrino.elf" in the same folder.
#include <cstring>
#include <debug.h>
#include <fcntl.h>
#include <iopheap.h>
#include <kernel.h>
#include <loadfile.h>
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

/* Neutrino's only segment lies near the end of memory, so it can be put in place from here. PS2SDK's LoadELFFromFile() has the I/O processor read
 * the file and has been seen to hang there on a console, with a green screen. */
static u32 load(const char *name)
{
	static u8 image[NEUTRINO_SIZE + 64] __attribute__((aligned(64)));
	int fd = open(name, O_RDONLY), n = 0, r = 1;
	if (fd < 0) stop("This file is missing or can't be read:", name);
	while (r > 0 && n < (int)sizeof(image)) {
		r = read(fd, image + n, 16384 < sizeof(image) - n ? 16384 : sizeof(image) - n);
		if (r > 0) n += r;
		scr_printf(".");
	}
	close(fd);
	scr_printf(" %d bytes\n", n);
	u32 sum = 0;
	for (int i = 0; i < n; i++) sum = (sum << 5 | sum >> 27) ^ image[i];
	if (n != NEUTRINO_SIZE || sum != NEUTRINO_SUM) stop("This file is damaged. Copy the kit to the drive again:", name);
	struct Header { u8 a[24]; u32 entry, segments, b[2]; u16 c[2], count, d[3]; } &h = *reinterpret_cast<Header *>(image);
	struct Segment { u32 type, offset, address, c, in_file, size, d[2]; } *p = reinterpret_cast<Segment *>(image + h.segments);
	extern u8 _end[];
	for (int i = 0; i < h.count; i++) {
		if (p[i].type != 1) continue;
		if (p[i].address < reinterpret_cast<u32>(_end) + 0x100000 || p[i].address + p[i].size > 0x01F00000) stop("No room for this file:", name);
		memcpy(reinterpret_cast<void *>(p[i].address), image + p[i].offset, p[i].in_file);
		memset(reinterpret_cast<void *>(p[i].address + p[i].in_file), 0, p[i].size - p[i].in_file);
	}
	return h.entry;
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
	init_scr();
	scr_printf("\n\n   PS2-IRX-ME starter\n\n   Reading %s\n", file);
	u32 entry = load(file);
	scr_printf("   The copy is good. Starting Neutrino. If this text stays for more than\n   a minute, take a photo of it.\n");
	static char *arguments[17];
	arguments[0] = file;
	for (int i = 0; i < count; i++) arguments[i + 1] = options[i];
	SifLoadFileExit();
	SifExitIopHeap();
	SifExitRpc();
	FlushCache(0);
	FlushCache(2);
	ExecPS2(reinterpret_cast<void *>(entry), nullptr, count + 1, arguments);
	for (;;) ;
}
