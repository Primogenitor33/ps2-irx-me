#include "util.hpp"
#include <cerrno>
#include <cstdlib>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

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

#ifdef _WIN32
// Paths and arguments are UTF-8 here, and wide on the way to Windows.
static std::wstring wide(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())).wstring(); }
static std::string narrow(const std::wstring &s) { auto u = fs::path(s).u8string(); return { u.begin(), u.end() }; }

std::optional<std::string> environment(const char *name)
{
	const wchar_t *v = _wgetenv(wide(name).c_str());
	return v ? std::optional(narrow(v)) : std::nullopt;
}
void set_environment(const char *name, const std::string &value) { _wputenv_s(wide(name).c_str(), wide(value).c_str()); }
fs::path own_program(const char *)
{
	wchar_t name[32768];
	return std::wstring(name, GetModuleFileNameW(nullptr, name, std::size(name)));
}
std::vector<std::string> arguments(int, char **)
{
	int n = 0;
	wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
	std::vector<std::string> v;
	for (int i = 1; i < n; i++) v.push_back(narrow(w[i]));
	LocalFree(w);
	return v;
}
fs::path temporary_folder()
{
	for (u32 i = GetCurrentProcessId(); ; i += 7919)
		if (fs::path t = fs::temp_directory_path() / std::format("irxme-{}", i); fs::create_directory(t)) return t;
}

// As CommandLineToArgvW() and the C library take it apart again.
static std::wstring quoted(const std::wstring &s)
{
	if (!s.empty() && s.find_first_of(L" \t\"") == s.npos) return s;
	std::wstring q = L"\"";
	std::size_t slashes = 0;
	for (wchar_t c : s) {
		if (c == L'"') q.append(slashes + 1, L'\\');
		slashes = c == L'\\' ? slashes + 1 : 0;
		q += c;
	}
	return q.append(slashes, L'\\') + L"\"";
}
std::string run(const std::vector<std::string> &command)
{
	std::string line, text;
	std::wstring all;
	for (auto &s : command) { line += s + " "; all += (all.empty() ? L"" : L" ") + quoted(wide(s)); }
	SECURITY_ATTRIBUTES inherit{ sizeof inherit, nullptr, TRUE };
	HANDLE out, in;
	if (!CreatePipe(&out, &in, &inherit, 0)) fail("CreatePipe failed");
	SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
	STARTUPINFOW start{};
	start.cb = sizeof start;
	start.dwFlags = STARTF_USESTDHANDLES;
	start.hStdOutput = start.hStdError = in;
	PROCESS_INFORMATION process{};
	const BOOL good = CreateProcessW(nullptr, all.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process);
	const DWORD error = GetLastError();
	CloseHandle(in);
	if (!good) { CloseHandle(out); fail("{}\n{} can't be started (Windows error {})", line, command[0], error); }
	char buf[4096];
	for (DWORD n; ReadFile(out, buf, sizeof buf, &n, nullptr) && n; ) text.append(buf, n);
	CloseHandle(out);
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD status = 1;
	GetExitCodeProcess(process.hProcess, &status);
	CloseHandle(process.hProcess);
	CloseHandle(process.hThread);
	std::erase(text, '\r');
	if (status) fail("{}\n{}{}", line, text, status >= 0xC0000000 ? std::format("Windows error {:#x}", status) : "");
	return text;
}
#else
std::optional<std::string> environment(const char *name)
{
	const char *v = std::getenv(name);
	return v ? std::optional<std::string>(v) : std::nullopt;
}
void set_environment(const char *name, const std::string &value) { setenv(name, value.c_str(), 1); }
fs::path own_program(const char *called)
{
	std::error_code none;
	fs::path p = fs::read_symlink("/proc/self/exe", none);
	return p.empty() ? fs::weakly_canonical(called) : p;
}
std::vector<std::string> arguments(int argc, char **argv) { return { argv + 1, argv + argc }; }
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
#endif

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
