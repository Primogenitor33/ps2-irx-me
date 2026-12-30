#include "util.hpp"
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sys/wait.h>
#include <unistd.h>

Bytes load(const fs::path &p)
{
	std::ifstream f(p, std::ios::binary);
	if (!f) fail("can't open {}", p.string());
	return Bytes(std::istreambuf_iterator<char>(f), {});
}
std::string load_text(const fs::path &p) { Bytes b = load(p); return { b.begin(), b.end() }; }
void save(const fs::path &p, std::span<const u8> d)
{
	if (p.has_parent_path()) fs::create_directories(p.parent_path());
	std::ofstream f(p, std::ios::binary);
	f.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
	if (!f) fail("can't write {}", p.string());
}
void save(const fs::path &p, std::string_view s) { save(p, std::span(reinterpret_cast<const u8 *>(s.data()), s.size())); }
fs::path temporary_folder()
{
	std::string t = (fs::temp_directory_path() / "irxme-XXXXXX").string();
	if (!mkdtemp(t.data())) fail("can't create a temporary folder");
	return t;
}

std::string run(const std::vector<std::string> &command)
{
	int out[2];
	if (pipe(out)) fail("pipe failed");
	pid_t pid = fork();
	if (pid < 0) fail("fork failed");
	if (!pid) {
		dup2(out[1], 1); dup2(out[1], 2);
		close(out[0]); close(out[1]);
		std::vector<char *> argv;
		for (auto &s : command) argv.push_back(const_cast<char *>(s.c_str()));
		argv.push_back(nullptr);
		execvp(argv[0], argv.data());
		std::string e = command[0] + ": " + std::strerror(errno) + "\n";
		(void)!write(2, e.data(), e.size());
		_exit(127);
	}
	close(out[1]);
	std::string text;
	char buf[4096];
	for (ssize_t n; (n = read(out[0], buf, sizeof buf)) > 0; ) text.append(buf, static_cast<std::size_t>(n));
	close(out[0]);
	int status = 0;
	waitpid(pid, &status, 0);
	if (status) {
		std::string line;
		for (auto &s : command) line += s + " ";
		fail("{}\n{}", line, text);
	}
	return text;
}

Elf::Elf(Bytes d) : data(std::move(d))
{
	std::span<const u8> b = data;
	if (b.size() < 52 || std::memcmp(b.data(), "\x7f" "ELF\1\1", 6)) fail("not a 32-bit little-endian ELF file");
	entry = at<u32>(b, 24);
	u32 ph = at<u32>(b, 28), sh = at<u32>(b, 32);
	for (int i = 0; i < at<u16>(b, 44); i++) {
		auto w = at<std::array<u32, 8>>(b, ph + 32 * i);
		segments.push_back({ w[0], w[1], w[2], w[4], w[5] });
	}
	for (int i = 0; i < at<u16>(b, 48); i++) {
		auto w = at<std::array<u32, 10>>(b, sh + 40 * i);
		sections.push_back({ std::to_string(w[0]), w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9] });
	}
	auto string = [&](u32 table, u32 offset) { return std::string(reinterpret_cast<const char *>(&data.at(sections.at(table).offset + offset))); };
	if (!sections.empty())
		for (u32 names = at<u16>(b, 50); auto &s : sections) s.name = string(names, static_cast<u32>(std::stoul(s.name)));
	for (auto &s : sections)
		if (s.type == 2)
			for (u32 i = 0; i < s.size / 16; i++) {
				auto w = at<std::array<u32, 4>>(b, s.offset + 16 * i);
				symbols.push_back({ string(s.link, w[0]), w[1], static_cast<u8>(w[3]), static_cast<u16>(w[3] >> 16) });
			}
}
const Elf::Section *Elf::section(std::string_view name) const
{
	for (auto &s : sections) if (s.name == name) return &s;
	return nullptr;
}
Bytes Elf::contents(const Section &s) const
{
	if (s.type == 8) return Bytes(s.size);
	return { data.begin() + s.offset, data.begin() + s.offset + s.size };
}
u32 Elf::symbol(std::string_view name) const
{
	for (auto &s : symbols) if (s.name == name && s.section) return s.value;
	fail("symbol {} not found", name);
}
bool Elf::word(u32 a, u32 &out) const
{
	for (auto &s : segments)
		if (s.type == 1 && a >= s.address && a + 4 <= s.address + s.file_size) { out = at<u32>(data, s.offset + a - s.address); return true; }
	return false;
}
