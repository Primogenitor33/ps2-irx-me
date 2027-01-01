// Compiles and links everything that runs on the PS2.
#include "tool.hpp"
#include <irxme/ram.hpp>
#include <irxme/payload.hpp>
#include <functional>
#include <algorithm>
#include <future>
#include <regex>
#include <set>
#include <irxme/library.hpp>
using irxme::Game;

static fs::path sdk()
{
	static const fs::path p = [] {
		auto e = environment("PS2SDK");
		if (!e || !fs::exists(fs::path(*e) / "iop/startup/linkfile")) fail("Set PS2DEV and PS2SDK first, see docs/TOOLCHAIN.md");
		return fs::path(*e);
	}();
	return p;
}
using Words = std::vector<std::string>;
static Words operator+(Words a, const Words &b) { a.insert(a.end(), b.begin(), b.end()); return a; }

static const std::string EE = "mips64r5900el-ps2-elf-", IOP = "mipsel-none-elf-";
static const Words CXX = { "-std=c++23", "-ffreestanding", "-fno-builtin", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics",
	"-fno-use-cxa-atexit", "-G0", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-missing-field-initializers" };

static Words includes(const Entry &e)
{
	Words w;
	for (auto d : { "include", "lib", "games", "test" }) w.push_back("-I" + (root() / d).string());
	w.push_back(std::format("-DIRXME_GAME={}", e.game.id));
	return w;
}
static void compile(const Words &command, const fs::path &source, const fs::path &out, std::string_view mode = "-c")
{
	fs::create_directories(out.parent_path());
	std::string messages = run(command + Words{ std::string(mode), source.string(), "-o", out.string() });
	if (!messages.empty()) say("{}", messages);
}

// ---- EE -----------------------------------------------------------------------
static Words ee_flags(const Entry &e, bool game_abi)
{
	Words w = Words{ EE + "g++", "-march=r5900", "-O2", "-mno-abicalls", "-fno-pic", "-fno-tree-loop-distribute-patterns" } + CXX + includes(e);
	// Games of the time were built with the EABI. The toolchain's default (n32)
	// numbers mixed int/float arguments differently and would call game functions
	// with their arguments in the wrong registers.
	return game_abi ? w + Words{ "-mabi=eabi", "-mlong32", "-fno-shrink-wrap" } : w;
}

// The PS2 kernel saves a thread's registers on the thread's own stack with 128-bit
// stores, which ignore the low four address bits. In EABI mode the compiler only
// aligns frames to 8 bytes. When the game switches threads while such a frame is
// active, the saved registers overlap and $gp and $at come back damaged.
//
// There is no compiler option for this, so the compiler's assembly is adjusted: a
// function whose frame is off by 8 gets 8 more bytes at the bottom, and everything
// it keeps on the stack moves up by 8. Needs -fno-shrink-wrap, so that the frame
// exists during the whole function.
static std::vector<std::string> align_function(const std::vector<std::string> &lines, const std::string &where)
{
	static const std::regex frame(R"(\s*\.frame\s+\$(\w+),(\d+),\$31\s*#.*args=\s*(\d+).*)"), sp(R"(\$(sp|29)\b)"),
		adjust(R"((\s*addiu\s+\$sp,\$sp,)(-?\d+)\s*)"), pointer(R"((\s*)addiu(\s+\$\w+,\$sp,)(-?\d+)\s*)"),
		copy(R"((\s*)move(\s+\$\w+,\$sp)\s*)"), memory(R"((.*?)(-?\d+)\(\$sp\)\s*)"), jump(R"(\s*(j|jr|jal|jalr|b\w*)\s.*)"),
		stored(R"(\s*s[bhwdq]\s+\$sp,.*)"), computed(R"(\s*(addu|subu|sltu|or)\s+\$(?!sp\b).*)");
	std::smatch m;
	int size = -1, outgoing = 0, frames = 0;
	for (auto &l : lines)
		if (std::regex_match(l, m, frame)) {
			if (m[1] != "sp" && m[1] != "29") fail("{}: uses alloca or a variable-length array, which can't be aligned", where);
			size = std::stoi(m[2]);
			outgoing = std::stoi(m[3]);
		}
	if (size < 0) fail("{}: no frame information in the compiler's output", where);
	if (size % 16 == 0) return lines;

	std::vector<std::string> out;
	bool inline_assembly = false;
	for (auto &l : lines) {
		if (l.starts_with("#APP")) inline_assembly = true;
		if (l.starts_with("#NO_APP")) inline_assembly = false;
		std::string code = l.substr(0, l.find('#'));
		std::string trimmed = code.substr(std::min(code.size(), code.find_first_not_of(" \t")));
		if (!std::regex_search(code, sp) || trimmed.starts_with('.')) { out.push_back(l); continue; }
		if (inline_assembly) fail("{}: inline assembly uses $sp in a function whose frame has to be adjusted", where);
		if (std::regex_match(code, m, adjust)) {
			int n = std::stoi(m[2]);
			if (std::abs(n) != size) fail("{}: unexpected change of $sp", where);
			frames += n < 0;
			out.push_back(m[1].str() + std::to_string(n + (n > 0 ? 8 : -8)));
			continue;
		}
		if (std::regex_match(code, m, pointer)) { out.push_back(m[1].str() + "addiu" + m[2].str() + std::to_string(std::stoi(m[3]) + 8)); continue; }
		if (std::regex_match(code, m, copy)) { out.push_back(m[1].str() + "addiu" + m[2].str() + ",8"); continue; }
		std::string rest = code, tail;
		if (std::regex_match(code, m, memory)) {              // [0, outgoing) are arguments for functions called from here
			int o = std::stoi(m[2]);
			rest = m[1];
			tail = std::format("{}($sp)", o >= 0 && o < outgoing ? o : o + 8);
		}
		if (std::regex_search(rest, sp)) {                    // the address itself is a value: sw $sp,.. or addu $2,$sp,$3
			if (!std::regex_match(rest, stored) && !std::regex_match(rest, computed)) fail("{}: don't know how to adjust '{}'", where, trimmed);
			std::size_t k = out.size();                       // in a delay slot, compute it before the jump
			while (k && (out[k - 1].find_first_not_of(" \t") == std::string::npos || out[k - 1][out[k - 1].find_first_not_of(" \t")] == '.')) k--;
			bool slot = false;
			if (k && std::regex_match(out[k - 1], jump))
				for (std::size_t i = k > 4 ? k - 4 : 0; i + 1 < k; i++) slot |= out[i].find("noreorder") != std::string::npos;
			out.insert(slot ? out.begin() + static_cast<long>(k - 1) : out.end(), "\t.set\tnoat\n\taddiu\t$1,$sp,8\n\t.set\tat");
			rest = std::regex_replace(rest, sp, "$$1");
			out.push_back("\t.set\tnoat\n" + rest + tail + "\n\t.set\tat");
			continue;
		}
		if (tail.empty()) fail("{}: don't know how to adjust '{}'", where, trimmed);
		out.push_back(rest + tail);
	}
	if (frames != 1) fail("{}: expected exactly one place that sets up the frame", where);
	return out;
}
std::string align_stack(const std::string &assembly, const std::string &file)
{
	static const std::regex begin(R"(\s*\.ent\s+(\S+).*)"), end(R"(\s*\.end\s.*)");
	std::string out, name;
	std::vector<std::string> body;
	std::smatch m;
	for (std::size_t i = 0; i < assembly.size(); ) {
		std::size_t e = std::min(assembly.find('\n', i), assembly.size());
		std::string l = assembly.substr(i, e - i);
		i = e + 1;
		if (std::regex_match(l, m, begin)) { name = m[1]; body.clear(); }
		if (name.empty()) { out += l + "\n"; continue; }
		body.push_back(l);
		if (std::regex_match(l, end)) {
			for (auto &x : align_function(body, file + ": " + name + "()")) out += x + "\n";
			name.clear();
		}
	}
	return out;
}
// Code that follows the game's calling convention and runs on its threads.
static void compile_for_game(const Entry &e, const fs::path &source, const fs::path &object, const Words &more = {})
{
	Words flags = ee_flags(e, true) + more;
	if (source.extension() != ".cpp") { compile(flags, source, object); return; }
	fs::path raw = object, fixed = object;
	raw.replace_extension(".raw.s");
	fixed.replace_extension(".s");
	compile(flags, source, raw, "-S");
	std::string assembly = load_text(raw);
	std::erase(assembly, '\r');                             // the compiler for Windows writes them
	save(fixed, align_stack(assembly, source.string()));
	compile(flags, fixed, object);
}

static const char *const DISCARD = "\t/DISCARD/ : { *(.reginfo) *(.MIPS.*) *(.pdr) *(.comment) *(.gnu.*) *(.eh_frame) *(.mdebug*) *(.note*) }\n";
static const char *const CONTENT = "*(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) *(.sdata*)";
static Elf link(const Words &command, const std::string &script, const fs::path &out)
{
	fs::path s = out;
	save(s.replace_extension(".ld"), script);
	run(command + Words{ "-T", s.string(), "-o", out.string() });
	Elf e(load(out));
	for (auto &x : e.sections)
		if (x.name.starts_with(".init_array") || x.name.starts_with(".ctors"))
			fail("{}: a global variable needs a constructor at start-up, and nothing would run it. Make it constexpr or constinit", out.stem().string());
	return e;
}
static const Words EE_LD = { EE + "ld" }, GAME_LD = { EE + "ld", "-m", "elf32lr5900" };

static Elf loader(const Entry &e, const fs::path &out, const Words &defines)
{
	compile(ee_flags(e, false) + defines, root() / "loader/loader.cpp", out.string() + ".o");
	return link(EE_LD + Words{ out.string() + ".o" },
	            std::format("ENTRY(on_trigger)\nSECTIONS {{\n\t. = {:#x};\n\t.text : {{ {} *(.bss .bss.* COMMON) }}\n{}}}\n", e.game.loader(), CONTENT, DISCARD), out.string() + ".elf");
}
static void agent(const Entry &e, const fs::path &out)
{
	compile(ee_flags(e, false), root() / "core/ee/agent.cpp", out / "agent.o");
	Elf a = link(EE_LD + Words{ (out / "agent.o").string() },
		std::format("ENTRY(agent_entry)\nSECTIONS {{\n\t. = {:#x};\n\t.text : {{ KEEP(*(.header)) {} . = ALIGN(16); }}\n"
		            "\t.bss (NOLOAD) : {{ __bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(16); __bss_end = .; }}\n"
		            "\tASSERT(. <= {:#x}, \"the EE agent is too large\")\n{}}}\n", e.game.agent(), CONTENT, e.game.agent() + irxme::Game::AGENT_SIZE, DISCARD), out / "agent.elf");
	save(out / "agent.bin", a.contents(*a.section(".text")));
}

// ---- IOP ----------------------------------------------------------------------
static Words iop_flags(const Entry &e)
{
	return Words{ IOP + "g++", "-D_IOP", "-Os", "-msoft-float", "-mno-explicit-relocs" } + CXX + includes(e) +
		Words{ "-isystem", (root() / "include/iop").string(), "-isystem", (sdk() / "iop/include").string(), "-isystem", (sdk() / "common/include").string() };
}

// An IRX has no linker to find functions for it: it carries tables that name a
// library and a number for each. PS2SDK's headers say which is which.
struct Import { std::string library; int number; };
struct Library { int major, minor; };
static const std::pair<std::map<std::string, Import>, std::map<std::string, Library>> &known_imports()
{
	static const auto tables = [] {
		std::pair<std::map<std::string, Import>, std::map<std::string, Library>> t;
		int n = 4;
#define NUMBER(name) t.first["irxme_" #name] = { "irxme", n++ };
		IRXME_LIBRARY(NUMBER)
		t.second["irxme"] = { 1, 1 };
		const std::regex table(R"(DECLARE_IMPORT_TABLE\((\w+)\s*,\s*(\d+)\s*,\s*(\d+)\))"), function(R"(#define\s+I_\w+\s+DECLARE_IMPORT\((\d+)\s*,\s*(\w+)\))");
		for (auto h : { "loadcore", "thbase", "thsemap", "thevent", "thmsgbx", "intrman", "sifman", "sifcmd", "modload", "ioman", "stdio", "sysclib", "sysmem",
		                "vblank", "timrman", "dmacman", "excepman", "heaplib", "libsd", "cdvdman", "loadfile", "atad", "xsio2man", "usbd", "iomanX" }) {
			fs::path p = sdk() / "iop/include" / (std::string(h) + ".h");
			if (!fs::exists(p)) continue;
			std::string text = load_text(p);
			std::smatch m;
			if (!std::regex_search(text, m, table)) continue;
			std::string library = m[1];
			t.second.try_emplace(library, std::stoi(m[2]), std::stoi(m[3]));
			for (std::sregex_iterator i(text.begin(), text.end(), function), end; i != end; ++i)
				t.first.try_emplace((*i)[2], library, std::stoi((*i)[1]));
		}
		return t;
	}();
	return tables;
}
static std::string import_tables(const std::vector<fs::path> &objects, const std::string &name)
{
	std::set<std::string> defined, wanted;
	for (auto &o : objects)
		for (auto &s : Elf(load(o)).symbols)
			if (s.global() && !s.name.empty()) (s.section ? defined : wanted).insert(s.name);
	std::map<std::string, std::map<int, std::string>> libraries;
	auto &[functions, versions] = known_imports();
	for (auto &w : wanted) {
		if (defined.contains(w) || w.starts_with("irxme_variables")) continue;     // from the linker script
		auto f = functions.find(w);
		if (f == functions.end()) fail("{}: {} is not defined, and no IOP library provides it", name, w);
		libraries[f->second.library][f->second.number] = w;
	}
	std::string s = "// Generated: the functions this module imports.\nasm(R\"(\n\t.text\n";
	for (auto &[library, list] : libraries) {
		auto [major, minor] = versions.at(library);
		s += std::format("\t.word 0x41e00000, 0\n\t.byte {}, {}, 0, 0\n\t.ascii \"{}\"\n\t.fill {}, 1, 0\n", minor, major, library, 8 - library.size());
		for (auto &[number, f] : list) s += std::format("\t.globl {0}\n{0}:\t.word 0x03e00008, {1:#x}\n", f, 0x24000000 | number);
		s += "\t.word 0, 0\n";
	}
	return s + ")\");\n";
}
static void link_irx(const Entry &e, std::vector<fs::path> objects, const fs::path &out, bool exports = false)
{
	fs::path work = out.parent_path() / "obj" / out.stem();
	save(work / "imports.cpp", import_tables(objects, out.stem().string()));
	compile(iop_flags(e) + Words{ "-fno-toplevel-reorder" }, work / "imports.cpp", work / "imports.o");
	objects.push_back(work / "imports.o");
	// C++ puts inline functions and variables in sections of their own, which
	// PS2SDK's linker script doesn't mention.
	std::string script = load_text(sdk() / "iop/startup/linkfile");
	for (auto s : { ".text", ".data", ".bss" })
		if (std::string from = std::format("*({})", s); script.contains(from)) script.replace(script.find(from), from.size(), std::format("*({0} {0}.*)", s));
	for (auto [at, before, after] : { std::tuple{ "*(.bss .bss.*)", "irxme_variables = .; ", "" }, { "*(COMMON)", "", " . = ALIGN(4); irxme_variables_end = .;" } }) {
		if (!script.contains(at)) fail("PS2SDK's linker script has no {}", at);      // clean_start.hpp needs both
		script.replace(script.find(at), std::strlen(at), std::string(before) + at + after);
	}
	save(work / "irx.ld", script);
	Words link{ IOP + "gcc", "-nostdlib", "-dc", "-r", "-Wl,--force-group-allocation", "-T", (work / "irx.ld").string(), "-o", (work / "linked.elf").string() };
	for (auto &o : objects) link.push_back(o.string());
	run(link);
	for (auto &s : Elf(load(work / "linked.elf")).sections)
		if ((s.name == ".init_array" || s.name == ".ctors") && s.size)
			fail("{}: a global variable needs a constructor at start-up, and nothing would run it. Make it constexpr or constinit", out.stem().string());
	run({ IOP + "strip", "--strip-unneeded", "--remove-section=.pdr", "--remove-section=.comment", "--remove-section=.mdebug.abi32",
	      "--remove-section=.gnu.attributes", "-o", (work / "stripped.elf").string(), (work / "linked.elf").string() });
	Words fix{ "iopfixup", "--rb", "--irx1", "-o", out.string(), (work / "stripped.elf").string() };
	if (!exports) fix.insert(fix.begin() + 1, "--allow-zero-text");
	run(fix);
}

// ---- plugins --------------------------------------------------------------------
static std::vector<fs::path> sources(const fs::path &folder)
{
	std::vector<fs::path> v;
	if (fs::is_directory(folder))
		for (auto &f : fs::directory_iterator(folder))
			if (f.path().extension() == ".cpp" || f.path().extension() == ".S") v.push_back(f.path());
	std::ranges::sort(v);
	return v;
}
// EE code goes wherever there is room, so its file says which words depend on
// that. The linker keeps its own list, and to be sure that ours is right, the code
// is linked for a second address and compared with what would be made of it.
static std::vector<irxme::RamRelocation> relocations(const Elf &elf, const std::string &name, u32 base, const std::function<u32(u32)> &place)
{
	std::vector<irxme::RamRelocation> out;
	std::span<const u8> d = elf.data;
	for (auto &s : elf.sections) {
		if (s.type != 4 && s.type != 9) continue;            // RELA, REL
		auto &code = elf.sections.at(s.info);
		if (!(code.flags & 2)) continue;
		struct Item { u32 at, symbol, type; };
		std::vector<Item> list;
		for (u32 i = 0; i < s.size; i += s.entry) list.push_back({ at<u32>(d, s.offset + i), at<u32>(d, s.offset + i + 4) >> 8, d[s.offset + i + 4] });
		auto word = [&](u32 a) { return at<u32>(d, code.offset + a - code.address); };
		for (std::size_t i = 0; i < list.size(); i++) {
			auto [a, symbol, type] = list[i];
			const u16 section = elf.symbols.at(symbol).section;
			if (!section || section == 0xfff1 || elf.sections.at(section).name != ".text") continue;   // a fixed address in the game
			const u32 w = word(a), where = place(a);
			u32 target;
			if (type == 2) { target = w; type = irxme::RAM_WORD; }
			else if (type == 4) { target = (w & 0x03FFFFFF) << 2 | (a & 0xF0000000); type = irxme::RAM_JUMP; }
			else if (type == 6) { target = w & 0xFFFF; type = irxme::RAM_LOW; }
			else if (type == 5) {
				auto low = std::find_if(list.begin() + i, list.end(), [&](auto &x) { return x.type == 6 && x.symbol == symbol; });
				if (low == list.end()) fail("{}: %hi without a matching %lo at {:08X}", name, a);
				target = (w << 16) + static_cast<u32>(static_cast<std::int16_t>(word(low->at)));
				type = irxme::RAM_HIGH;
			} else if (type == 10 || type == 0) continue;        // a branch within the code
			else fail("{}: relocation type {} at {:08X} is not supported", name, type, a);
			out.push_back({ where | type, target - base });
		}
	}
	return out;
}
// Appends the edits of the game: {address, bytes, words...}... Returns where each word of them went.
static std::map<u32, u32> add_patches(const Elf &elf, const std::set<std::string> &patches, const std::string &name, Bytes &file)
{
	std::map<u32, u32> moved;                                 // address in the game -> offset in the file
	auto number = [&](u32 v) { for (int i = 0; i < 4; i++) file.push_back(static_cast<u8>(v >> 8 * i)); };
	u32 previous_end = 0;
	for (auto &p : patches) {
		auto *s = elf.section(p);
		if (!s || !s->size) continue;
		if (s->address % 4 || s->size % 4) fail("{}: patch {} must consist of whole words", name, p.substr(4));
		if (s->address < previous_end) fail("{}: patches overlap at {:08X}", name, s->address);
		previous_end = s->address + s->size;
		number(s->address); number(s->size);
		for (u32 i = 0; i < s->size; i += 4) moved[s->address + i] = static_cast<u32>(file.size()) + i;
		Bytes b = elf.contents(*s);
		file.insert(file.end(), b.begin(), b.end());
	}
	return moved;
}
// The address the plugin asks for, or 0: install() finds a place then.
static u32 payload_address(const Entry &e, const std::vector<fs::path> &files, const std::string &name)
{
	const std::regex slot(R"((?:^|\n)\s*IRXME_EE_SLOT\((\d+)\))"), exact(R"((?:^|\n)\s*IRXME_EE_ADDRESS\((0[xX][0-9a-fA-F]+)\))");
	std::smatch m;
	u32 number = 0;
	bool fixed = false;
	for (auto &f : files) {
		std::string text = load_text(f);
		if (std::regex_search(text, m, exact)) return static_cast<u32>(std::stoul(m[1], nullptr, 16));
		if (std::regex_search(text, m, slot)) { number = static_cast<u32>(std::stoul(m[1])); fixed = true; }
		fixed |= text.contains("IRXME_FIRST_VARIABLES") || text.contains("IRXME_EE_BASE");      // needs the address when it is built
	}
	if (!fixed) return 0;
	const u32 slot_size = e.game.ee_slot();
	u32 a = (e.game.heap_end() & ~(slot_size - 1)) - (number + 1) * slot_size;
	if (a < e.game.heap()) fail("{}: IRXME_EE_SLOT({}) is outside the plugin memory of {}", name, number, e.game.id);
	return a;
}
// The list for move_code(), from offsets in the image.
static std::vector<u16> moves(std::vector<irxme::RamRelocation> list, const std::string &name)
{
	std::ranges::sort(list, {}, &irxme::RamRelocation::where);
	std::vector<u16> out;
	u32 last = 0, previous = ~0u;
	for (auto &r : list) {
		const u32 word = r.where / 4, kind = r.where & 3;
		if (word == previous) fail("{}: internal error, two relocations at {:08X}", name, word * 4);
		previous = word;
		for (; word - last >= irxme::MOVE_FAR; last += irxme::MOVE_FAR) out.push_back(irxme::MOVE_ON);
		const u32 k = kind == irxme::RAM_WORD ? irxme::MOVE_WORD : kind == irxme::RAM_JUMP ? irxme::MOVE_JUMP : kind == irxme::RAM_LOW ? irxme::MOVE_LOW : irxme::MOVE_HIGH;
		out.push_back(static_cast<u16>((word - last) << 2 | k));
		if (k == irxme::MOVE_HIGH) out.push_back(static_cast<u16>(r.target));
		last = word;
	}
	out.push_back(irxme::MOVE_END);
	return out;
}
static void payload(const Entry &e, const std::vector<fs::path> &files, const fs::path &work, const std::string &name)
{
	const u32 fixed = payload_address(e, files, name);
	Words objects;
	std::set<std::string> patches;
	u32 align = 64;                                          // a cache line, so that DMA is possible
	for (auto &f : files) {
		fs::path o = work / ("ee_" + f.stem().string() + ".o");
		// The name shows up in the linker's message if a header uses the address after all.
		compile_for_game(e, f, o, { fixed ? std::format("-DIRXME_EE_BASE={:#x}", fixed) : "-DIRXME_EE_BASE=this_needs_IRXME_EE_SLOT" });
		for (auto &s : Elf(load(o)).sections) {
			if (s.name.starts_with(".at.")) patches.insert(s.name);
			else if (s.flags & 2) align = std::max(align, static_cast<u32>(s.align));
		}
		objects.push_back(o.string());
	}
	struct Linked { Elf elf; Bytes file; u32 size; std::vector<irxme::RamRelocation> list; };
	auto build = [&](u32 base, const char *which) {
		std::string script = std::format("SECTIONS {{\n\t. = {:#x};\n\t.text : {{ *(.first) {} *(.bss .bss.* .sbss* COMMON) . = ALIGN(16); }}\n", base, CONTENT);
		for (auto &p : patches) script += std::format("\t{0} 0x{1} : {{ *({0}) }}\n", p, p.substr(4));
		Linked l{ link(GAME_LD + Words{ "--emit-relocs" } + objects, script + DISCARD + "}\n", work / (std::string(which) + ".elf")), {}, 0, {} };
		if (const Elf::Section *text = l.elf.section(".text")) l.file = l.elf.contents(*text);
		l.size = static_cast<u32>(l.file.size());
		auto moved = add_patches(l.elf, patches, name, l.file);
		for (int i = 0; i < 8; i++) l.file.push_back(0);
		if (!fixed) l.list = relocations(l.elf, name, base, [&](u32 a) { return moved.contains(a) ? moved[a] : a - base; });
		return l;
	};
	Linked a = build(fixed, "payload");
	for (std::size_t i = 0; i + 4 <= a.size; i += 4)
		if (u32 w = at<u32>(a.file, i); w >> 16 == 0x27BD && w % 16)
			say("warning: {}: $sp is changed by {} at {:08X}. Anything but a multiple of 16 can freeze the game", name, static_cast<std::int16_t>(w), fixed + i);
	std::vector<u16> list{ irxme::MOVE_END };
	if (!fixed) {
		const u32 other = 0x01A38000 & ~(align - 1);           // its low half rounds the upper one
		list = moves(a.list, name);
		Bytes again = a.file;
		irxme::move_code(again.data(), list.data(), other);
		if (again != build(other, "check").file) fail("{}: internal error, the code would not work at another address", name);
	}
	save(work / "payload.bin", a.file);
	const Elf::Section *text = a.elf.section(".text");
	std::string names, words;
	for (auto &s : a.elf.symbols)
		if (s.global() && s.section && s.section != 0xfff1 && !s.name.starts_with("_") && !s.name.starts_with("irxme_replace_") && s.name.find('.') == std::string::npos)
			names += !fixed && text == &a.elf.sections.at(s.section) ? std::format("inline constexpr irxme::Placed<payload> {}{{ {:#x} }};\n", s.name, s.value)
			                                                       : std::format("inline constexpr u32 {} = {:#010x};\n", s.name, s.value);
	for (u16 m : list) words += std::format("{}{},", words.size() % 120 > 110 ? "\n" : " ", m);
	save(work / "ee.hpp", std::format(R"(// Generated from the plugin's ee folder.
#pragma once
#include <irxme.hpp>
namespace ee {{
alignas(16) inline constinit unsigned char image[] = {{
#embed "payload.bin"
}};
inline constexpr unsigned short moves[] = {{{} }};
inline constinit irxme::Payload payload{{ {:#x}, {}, {}, image, moves }};
{}}}
)", words, fixed, a.size, align, names));
}
// ---- plugins that live in main RAM ------------------------------------------------
static void relocate(Bytes &image, u32 base, const std::vector<irxme::RamRelocation> &list)
{
	for (auto &r : list) {
		const std::size_t i = r.where & ~3u;
		u32 w = at<u32>(image, i);
		const u32 t = base + r.target;
		switch (r.where & 3) {
		case irxme::RAM_WORD: w = t; break;
		case irxme::RAM_JUMP: w = (w & 0xFC000000) | (t >> 2 & 0x03FFFFFF); break;
		case irxme::RAM_HIGH: w = (w & 0xFFFF0000) | ((t + 0x8000) >> 16); break;
		default: w = (w & 0xFFFF0000) | (t & 0xFFFF);
		}
		std::memcpy(&image[i], &w, 4);
	}
}
static fs::path build_ram(const Entry &e, const std::vector<fs::path> &files, const fs::path &work, const std::string &name, const fs::path &out)
{
	std::set<std::string> patches;
	Words objects;
	bool any = false;
	for (auto &f : files) {
		fs::path o = work / ("ee_" + f.stem().string() + ".o");
		compile_for_game(e, f, o);
		any |= load_text(f).find("#define IRXME_ANY_GAME") != std::string::npos;
		for (auto &s : Elf(load(o)).sections) {
			if (s.name.starts_with(".at.")) patches.insert(s.name);
			if (s.name == ".first") fail("{}: IRXME_FIRST_VARIABLES needs a fixed address, which a plugin in main RAM doesn't have", name);
			if ((s.flags & 2) && s.align > 64) fail("{}: a variable is aligned to {} bytes, at most 64 are possible", name, s.align);
		}
		objects.push_back(o.string());
	}
	struct Linked { Bytes file; u32 image, memory, patches; std::vector<irxme::RamRelocation> list; u32 info, api; };
	auto build = [&](u32 base, const char *which) {
		std::string script = std::format("SECTIONS {{\n\t. = {:#x};\n\t.text : {{ {} . = ALIGN(16); __image_end = .; *(.bss .bss.* .sbss* COMMON) . = ALIGN(16); }}\n", base, CONTENT);
		for (auto &p : patches) script += std::format("\t{0} 0x{1} : {{ *({0}) }}\n", p, p.substr(4));
		Elf elf = link(GAME_LD + Words{ "--emit-relocs" } + objects, script + DISCARD + "}\n", work / (std::string(which) + ".elf"));
		const Elf::Section *text = elf.section(".text");
		if (!text) fail("{}: no code", name);
		Linked l;
		l.memory = text->size;
		l.image = elf.symbol("__image_end") - base;
		l.file = elf.contents(*text);
		l.file.resize(l.image);
		for (std::size_t i = 0; i + 4 <= l.file.size(); i += 4)
			if (u32 w = at<u32>(l.file, i); w >> 16 == 0x27BD && w % 16)
				say("warning: {}: $sp is changed by {}. Anything but a multiple of 16 can freeze the game", name, static_cast<std::int16_t>(w));
		auto moved = add_patches(elf, patches, name, l.file);
		if (!moved.empty()) l.file.resize(l.file.size() + 8);
		l.patches = static_cast<u32>(l.file.size()) - l.image;
		l.list = relocations(elf, name, base, [&](u32 a) { return moved.contains(a) ? moved[a] : a - base; });
		l.info = elf.symbol("irxme_ram_info") - base;
		l.api = irxme::RAM_API_FIRST;
		for (auto &s : elf.symbols) if (s.name.starts_with("irxme_ram_api_")) l.api = std::max(l.api, static_cast<u32>(std::stoul(s.name.substr(14))));
		return l;
	};
	const Linked a = build(0x00912340, "ram"), b = build(0x01A3FFC0, "check");
	Bytes again = a.file;
	relocate(again, 0x01A3FFC0, a.list);
	if (again != b.file || a.memory != b.memory) fail("{}: internal error, the plugin would not work at another address", name);

	irxme::RamFile h{};
	h.magic = irxme::RAM_MAGIC; h.api = a.api;
	if (!any) std::strncpy(h.game, e.game.id, sizeof(h.game) - 1);
	h.image = a.image; h.memory = a.memory; h.patches = a.patches; h.info = a.info;
	h.relocations = static_cast<u32>(a.list.size());
	Bytes file(sizeof(h));
	std::memcpy(file.data(), &h, sizeof(h));
	file.insert(file.end(), a.file.begin(), a.file.end());
	auto *r = reinterpret_cast<const u8 *>(a.list.data());
	file.insert(file.end(), r, r + a.list.size() * sizeof(a.list[0]));
	save(out / (name + ".ram"), file);
	return out / (name + ".ram");
}
// Returns the file: <name>.irx, or <name>.ram if it lives in main RAM only.
fs::path build_plugin(const Entry &e, const fs::path &source, const fs::path &out)
{
	std::string name = fs::weakly_canonical(source).filename().string();
	auto files = sources(source), ee = sources(source / "ee");
	if (files.empty() && ee.empty()) fail("{}: no .cpp files", source.string());
	fs::path work = out / "obj" / name;
	fs::create_directories(work);
	if (files.empty()) return build_ram(e, ee, work, name, out);
	if (!ee.empty()) payload(e, ee, work, name);
	std::vector<fs::path> objects;
	for (auto &f : files) {
		if (!ee.empty() && load_text(f).find("#define IRXME_ANY_GAME") != std::string::npos)
			fail("{}: EE code has a fixed address, so the plugin can't be for any game", name);
		objects.push_back(work / (f.stem().string() + ".o"));
		compile(iop_flags(e) + Words{ "-I" + work.string(), "--embed-dir=" + work.string() }, f, objects.back());
	}
	link_irx(e, objects, out / (name + ".irx"));
	return out / (name + ".irx");
}

// ---- a whole game -----------------------------------------------------------------
Folders folders(const Entry &e) { return { root() / "build" / e.game.id, root() / "dist" / e.game.id }; }

// plugins/* are for every game; one in games/<id>/plugins wins over its namesake.
static std::map<std::string, fs::path> plugins(const Entry &e)
{
	std::map<std::string, fs::path> m;
	for (auto &d : { root() / "games" / e.game.id / "plugins", root() / "plugins" })
		if (fs::is_directory(d))
			for (auto &p : fs::directory_iterator(d)) if (fs::exists(p.path() / "main.cpp") || fs::is_directory(p.path() / "ee")) m.try_emplace(p.path().filename().string(), p.path());
	return m;
}
static void place(const fs::path &from, const fs::path &to)
{
	fs::create_directories(to.parent_path());
	fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}
void build_game(const Entry &e)
{
	const Game &g = e.game;
	if (const char *p = irxme::problem(g)) fail("{}: {}", g.id, p);
	auto [b, d] = folders(e);
	fs::remove_all(d);
	std::vector<std::future<void>> jobs;
	auto start = [&](auto f) { jobs.push_back(std::async(std::launch::async, f)); };

	fs::path patches = d / "patches", next = d / "next_to_game/irxme" / g.id;
	start([&] {
		save(patches / std::format("{:08X}.IrxLoader.pnach", g.crc), make_pnach(g, loader(e, b / "loader", {}), g.trigger, "IrxLoader",
			std::format("Loads host:irxme/{}/irxme.irx when the game loads its first module.", g.id)));
		if (g.late_trigger)
			save(patches / std::format("{:08X}.IrxLoaderLate.pnach", g.crc), make_pnach(g, loader(e, b / "loader_late", { "-DLATE" }), g.late_trigger, "IrxLoaderLate",
				"Fallback that starts later in the boot. Do not enable together with IrxLoader."));
		if (has_disc_loader(g))
			save(d / "disc" / std::format("{:08X}.IrxLoaderDisc.pnach", g.crc), make_pnach(g, loader(e, b / "loader_disc", { "-DDISC" }), g.trigger, "IrxLoaderDisc",
				"For \"irxme disc build\", not for PCSX2."));
		if (g.has_neutrino())
			save(d / "neutrino/config" / std::format("irxme-{}-disc.toml", g.id), make_neutrino_disc(std::format("irxme-{}", g.id))),
			save(d / "neutrino/config" / std::format("irxme-{}.toml", g.id), make_neutrino(g, loader(e, b / "loader_neutrino", { "-DPRELOADED" })));
	});
	start([&] {
		agent(e, b);
		compile(iop_flags(e), root() / "core/iop/exports.cpp", b / "obj/exports.o");
		compile(iop_flags(e) + Words{ "--embed-dir=" + b.string() }, root() / "core/iop/core.cpp", b / "obj/core.o");
		link_irx(e, { b / "obj/exports.o", b / "obj/core.o" }, b / "irxme.irx", true);
		place(b / "irxme.irx", next / "irxme.irx");
		if (g.has_neutrino()) place(b / "irxme.irx", d / "neutrino/modules" / std::format("irxme-{}.irx", g.id));
	});
	for (auto &[name, path] : plugins(e))
		start([&, name, path] {
			fs::path file = build_plugin(e, path, b / "plugins");
			place(file, next / file.filename());
		});
	if (g.has_neutrino())
		start([&] {
			build_plugin(e, root() / "hw/irxmefs", b / "neutrino");
			place(b / "neutrino/irxmefs.irx", d / "neutrino/modules/irxmefs.irx");
		});
	if (has_disc_loader(g))
		start([&] {
			for (std::string driver : { "hddfs", "discfs" }) {
				build_plugin(e, root() / "hw" / driver, b / "disc");
				place(b / "disc" / (driver + ".irx"), d / "disc" / (driver + ".irx"));
			}
			for (std::string driver : { "dev9", "atad" }) place(sdk() / "iop/irx" / ("ps2" + driver + ".irx"), d / "disc" / (driver + ".irx"));
		});
	known_imports();
	for (auto &j : jobs) j.wait();
	for (auto &j : jobs) j.get();
	fs::path list = root() / "games" / g.id / "plugins.txt";
	place(fs::exists(list) ? list : root() / "plugins/plugins.txt", next / "plugins.txt");
}

// ---- tests -------------------------------------------------------------------------
static std::string stand_in_sections(const Entry &e)
{
	const Game &g = e.game;
	std::map<u32, std::string> s{ { g.entry, "at_entry" }, { g.any_module_load(), "at_load_module" }, { 0x310000, "t0" }, { 0x311000, "t1" }, { 0x312000, "t2" }, { 0x320000, "t3" }, { 0x321000, "t4" } };
	if (g.code_loader) s[g.code_loader] = "t5";
	s[0x314000] = "t6";
	if (!g.load_module) { s[g.load_file.init] = "at_load_file_init"; s[g.load_file.call_rpc] = "at_call_rpc"; }
	else if (g.load_module != g.load_module_hook) s[g.load_module] = "at_public_load_module";
	extern const std::vector<StandIn> common_stand_ins;
	for (auto *v : { &common_stand_ins, &e.stand_ins }) for (auto &x : *v) s[x.address] = std::string("at_") + x.name;
	std::string out;
	for (auto &[a, name] : s) out += std::format("\t.{0} {1:#010x} : {{ *(.{0}) }}", name, a) + "\n";
	return out;
}
static std::map<std::string, fs::path> scenarios(const Entry &e)
{
	std::map<std::string, fs::path> m;
	for (auto &d : { root() / "test", root() / "games" / e.game.id / "test" })
		for (auto &f : fs::directory_iterator(d))
			if (std::string n = f.path().stem().string(); n.starts_with("scenario_") && f.path().extension() == ".cpp") m[n.substr(9)] = f.path();
	return m;
}
void build_tests(const Entry &e)
{
	fs::path b = folders(e).build / "test";
	compile(ee_flags(e, true), root() / "test/functions.cpp", b / "functions.o");
	std::string script = "ENTRY(game_entry)\nSECTIONS {\n" + stand_in_sections(e) + "\t. = 0x00200000;\n\t.text : { " + CONTENT + " *(.bss .bss.* COMMON) }\n" +
		"\t/DISCARD/ : { *(.at_*) *(.reginfo) *(.MIPS.*) *(.pdr) *(.comment) *(.gnu.*) *(.eh_frame) *(.mdebug*) }\n}\n";
	for (auto &[name, file] : scenarios(e)) {
		compile_for_game(e, file, b / (name + ".o"));
		link(GAME_LD + Words{ (b / "functions.o").string(), (b / (name + ".o")).string() }, script, b / (name + ".elf"));
	}
	build_plugin(e, root() / "test/testplug", b);
	build_plugin(e, root() / "test/anyplug", b);
	build_plugin(e, root() / "test/meetplug", b);
	build_plugin(e, root() / "test/bigplug", b);
	build_plugin(e, root() / "test/lateplug", b);
	build_plugin(e, root() / "test/ramplug", b);
	if (fs::path t = root() / "console/screen"; e.real() && fs::exists(t)) build_plugin(e, t, b / "console");   // only to see that it still compiles
	for (auto &other : all_games)                             // a plugin that must be refused
		if (&other != &e) { build_plugin(other, root() / "plugins/template", b / "wrong"); break; }
}
// Real PS2 programs that stand in for the game in PCSX2. A trailing word gives
// them the game's CRC, so that PCSX2 applies the shipped pnach.
void build_stand_in(const Entry &e)
{
	if (!e.game.load_module) fail("{} loads its modules from memory, the stand-in programs can't imitate that yet", e.game.id);
	fs::path b = folders(e).build / "pcsx2";
	Words libraries{ EE + "g++", "-std=c++23", "-march=r5900", "-O2", "-G0", "-D_EE", "-DPCSX2", "-w", "-fno-exceptions", "-fno-rtti",
		"-I" + (sdk() / "ee/include").string(), "-I" + (sdk() / "common/include").string() };
	compile(libraries + includes(e), root() / "test/functions.cpp", b / "functions.o");
	compile(libraries + includes(e), root() / "test/pcsx2.cpp", b / "pcsx2.o");
	std::string script = load_text(sdk() / "ee/startup/linkfile"), sections = stand_in_sections(e);
	sections = std::regex_replace(sections, std::regex(R"(\}\n)"), "} :text\n");
	script = std::regex_replace(script, std::regex(R"(\.text 0x00100000:)"), sections + "\t.text 0x00790000:");
	script = std::regex_replace(script, std::regex(R"(PROVIDE\(_end)"), "(_end");
	save(b / "link.ld", script);
	for (auto &[name, file] : scenarios(e)) {
		// The game's code uses another calling convention than the libraries. The
		// linker refuses to mix them, so the marks are removed from the assembly.
		compile_for_game(e, file, b / (name + ".game.o"));
		std::string s = load_text(b / (name + ".game.s")), out;
		static const std::regex marks(R"(\s*\.(section\s+\.mdebug|previous|gnu_attribute|module).*)");
		for (std::size_t i = 0; i < s.size(); ) {
			std::size_t end = std::min(s.find('\n', i), s.size());
			std::string l = s.substr(i, end - i);
			i = end + 1;
			if (!std::regex_match(l, marks)) out += l + "\n";
		}
		save(b / (name + ".s"), out);
		run({ EE + "gcc", "-march=r5900", "-G0", "-c", (b / (name + ".s")).string(), "-o", (b / (name + ".o")).string() });
		run({ EE + "g++", "-march=r5900", "-G0", "-T" + (b / "link.ld").string(), "-L" + (sdk() / "ee/lib").string(), "-Wl,-zmax-page-size=128", "-s",
		      "-o", (b / "raw.elf").string(), (b / "functions.o").string(), (b / "pcsx2.o").string(), (b / (name + ".o")).string(), "-ldebug" });
		Bytes d = load(b / "raw.elf");
		d.resize((d.size() + 3) & ~std::size_t{3});
		u32 crc = e.game.crc;
		for (std::size_t i = 0; i < d.size(); i += 4) crc ^= at<u32>(d, i);
		for (int i = 0; i < 4; i++) d.push_back(static_cast<u8>(crc >> 8 * i));
		save(b / name / "game.elf", d);
	}
}
