// patch ps2_netemu.elf payload.bin out.elf      until the launcher does this itself
#include "patch.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>

static std::vector<discmap::u8> load(const char *path) { std::ifstream f(path, std::ios::binary); return { std::istreambuf_iterator<char>(f), {} }; }
int main(int argc, char **argv)
{
	if (argc != 4) { std::puts("patch ps2_netemu.elf payload.bin out.elf"); return 2; }
	auto elf = load(argv[1]);
	const auto code = load(argv[2]);
	if (code.empty()) { std::puts("No code"); return 1; }
	if (const char *problem = discmap::patch(elf, code)) { std::puts(problem); return 1; }
	std::ofstream out(argv[3], std::ios::binary);
	out.write(reinterpret_cast<const char *>(elf.data()), static_cast<std::streamsize>(elf.size()));
	std::puts(out ? "Done" : "Can't write");
	return !out;
}
