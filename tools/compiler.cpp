// "irxme compiler": compiler/linux and compiler/windows, for programs that build plugins themselves. Each has this tool and the few
// parts of the PS2 compiler that plugins need. Works at once in a checkout: no installation, no settings.
#include "tool.hpp"
#include <algorithm>
#include <regex>

static fs::path stamp() { return root() / "compiler/irxme.hash"; }
static std::string source_hash()                           // FNV-1a over names and contents, whatever the line endings are
{
	u64 h = 0xCBF29CE484222325;
	auto add = [&](std::string_view s) { for (char c : s) if (c != '\r') h = (h ^ static_cast<u8>(c)) * 0x100000001B3; };
	std::vector<std::string> names;
	for (auto &f : own_sources()) names.push_back(fs::relative(f, root()).generic_string());
	std::ranges::sort(names);
	for (auto &n : names) { add(n); add(load_text(root() / n)); }
	return std::format("{:016x}\n", h);
}
void check_compiler()
{
	std::string s = load_text(stamp());
	std::erase(s, '\r');
	if (s != source_hash()) fail("the irxme programs in compiler/ are older than their source: run \"irxme compiler\" and commit them");
}

static void take(const fs::path &a, const fs::path &b)
{
	fs::create_directories(b.parent_path());
	const auto over = fs::copy_options::overwrite_existing;
	if (fs::is_directory(a)) { fs::create_directories(b); fs::copy(a, b, fs::copy_options::recursive | over); } else fs::copy_file(a, b, over);
}
static fs::path only(const fs::path &folder)                // the one folder in it, named after GCC's version
{
	for (auto &d : fs::directory_iterator(folder)) if (d.is_directory()) return d.path().filename();
	fail("{} is empty", folder.string());
}
static void copy_compiler(const fs::path &from, const fs::path &to, const std::optional<fs::path> &dlls)
{
	const fs::path sdk = environment("PS2SDK").value();     // one for both: ps2dev's downloads can differ in version
	const std::string exe = dlls ? ".exe" : "";
	std::string libraries;
	for (auto part : { "ee", "iop", "ps2sdk", "lib", "licenses" }) fs::remove_all(to / part);
	for (auto [side, target] : { std::pair{ "ee", "mips64r5900el-ps2-elf" }, std::pair{ "iop", "mipsel-none-elf" } }) {
		const fs::path a = from / side, b = to / side, gcc = fs::path("gcc") / target / only(a / "lib/gcc" / target);
		std::vector<fs::path> parts{ "lib" / gcc / "include" };
		for (auto program : { "g++", "gcc", "ld", "strip" }) parts.push_back(fs::path("bin") / (std::string(target) + "-" + program + exe));
		for (auto program : { "as", "ld" }) parts.push_back(fs::path(target) / "bin" / (program + exe));
		for (auto file : { "cc1plus" + exe, "collect2" + exe, std::string(dlls ? "liblto_plugin.dll" : "liblto_plugin.so") }) parts.push_back("libexec" / gcc / file);
		if (fs::exists(a / target / "include")) parts.push_back(fs::path(target) / "include");
		for (auto &p : parts) take(a / p, b / p);
		if (!dlls) libraries += run({ "ldd", (a / "libexec" / gcc / "cc1plus").string() });
	}
	for (auto part : { "iop/include", "iop/startup/linkfile", "common/include" }) take(sdk / part, to / "ps2sdk" / part);
	take(dlls ? from / "ps2sdk/bin/srxfixup.exe" : sdk / "bin/iopfixup", to / "ps2sdk/bin" / ("iopfixup" + exe));      // the same program
	if (dlls) {
		for (std::string dll : { "libgcc_s_dw2-1", "libgmp-10", "libiconv-2", "libisl-23", "libmpc-3", "libmpfr-6", "libwinpthread-1", "libzstd" })
			take(*dlls / "bin" / (dll + ".dll"), to / "lib" / (dll + ".dll"));
		take(*dlls / "share/licenses", to / "licenses");
	}
	const std::regex library(R"((lib(?:gmp|mpfr|mpc)\.so\S*) => (\S+))");      // the compiler's own, not every system has them
	for (std::sregex_iterator i(libraries.begin(), libraries.end(), library), end; i != end; ++i) take((*i)[2].str(), to / "lib" / (*i)[1].str());
}

// Always builds both irxme programs. The compilers only change with ps2dev, so they are taken on request: the one for Linux from
// $PS2DEV, the one for Windows from `windows`, ps2dev's download, unpacked. The DLLs it lacks are in `dlls`, a folder with bin/ and
// share/licenses/ from MSYS2's mingw32 packages.
void make_compiler(bool linux_too, const std::optional<fs::path> &windows, const std::optional<fs::path> &dlls)
{
	if (windows.has_value() != dlls.has_value()) fail("--windows and --dlls belong together");
	const auto ps2dev = environment("PS2DEV");
	if (!ps2dev || !environment("PS2SDK")) fail("Set PS2DEV and PS2SDK first, see docs/TOOLCHAIN.md");
	const fs::path to = root() / "compiler";
	if (linux_too) copy_compiler(*ps2dev, to / "linux", {});
	if (windows) copy_compiler(*windows, to / "windows", dlls);
	for (auto folder : { "linux", "windows" }) if (!fs::exists(to / folder / "ps2sdk")) fail("compiler/{} is missing, make it first", folder);
	auto build = build_command("g++", to / "linux/irxme");
	build.insert(build.end(), { "-static", "-s" });
	run(build);
	build = build_command("x86_64-w64-mingw32-g++-posix", to / "windows/irxme.exe");
	build.insert(build.end(), { "-static", "-s", "-lstdc++exp", "-Wl,--no-insert-timestamp" });
	run(build);
	save(stamp(), source_hash());
	say("{}", to.string());
}
