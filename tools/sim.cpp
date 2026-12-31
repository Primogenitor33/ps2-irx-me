#include "sim.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <regex>

static u64 sx(u64 v) { return static_cast<u64>(static_cast<s64>(static_cast<s32>(v))); }
constexpr u64 TRASH = 0xDEADDEADDEADDEAD;
constexpr u32 SAVED_SP = 0x1230;                  // the PS2 has it at 0x10C0

// ---- processors -------------------------------------------------------------------
u8 *Cpu::address(u32 a, u32 n)
{
	if (a % n && !loose) fail("{}: unaligned {}-byte access at {:08x}", ee ? "EE" : "IOP", n, a);
	if (!ee) {
		a &= 0x1fffffff;
		if (a < 0x10000 || a >= 0x200000) fail("IOP: bad address {:08x}", a);
		return &memory[a];
	}
	if (a >> 29 == 4 || a >> 29 == 5) {
		if (status & 0x18) fail("EE: kernel address {:08x} from user mode", a);
		u32 p = a & 0x1fffffff;
		if (p < 0x80000) return &memory[p];
		if (p >= 0x1c000000 && p < 0x1c200000) return &(*bus)[p - 0x1c000000];
		fail("EE: bad kernel address {:08x}", a);
	}
	if (a >= 0x70000000 && a < 0x70004000) return &scratchpad[a - 0x70000000];
	if (a == 0x1000F130 || a == 0x1000F180) return &port[a == 0x1000F180 ? 8 : 0];
	if (a >= 0x20000000 && a < 0x22000000) a -= 0x20000000;
	if (a < 0x80000 || a >= 0x2000000) fail("EE: TLB miss {:08x}", a);
	return &memory[a];
}
u32 Cpu::fetch(u32 pc)
{
	if (ee) {
		if (pc % 4 || pc < 0x80000 || pc >= 0x2000000) fail("EE: fetch {:08x}", pc);
		if (cached[pc / 64] != generation) {
			cached[pc / 64] = generation;
			std::memcpy(&lines[(pc & ~63u) / 4], &memory[pc & ~63u], 64);
		}
		return lines[pc / 4];
	}
	u32 a = pc & 0x1fffffff;
	if (a % 4 || a < 0x10000 || a >= 0x200000) fail("IOP: fetch {:08x}", pc);
	return word(a);
}

void Cpu::step(Thread &c)
{
	const u32 pc = c.pc, w = fetch(pc);
	count += 8;
	if (ee && c.r[29] & 15) unaligned.insert(pc);
	u64 *r = c.r;
	const u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31, fn = w & 63;
	const s64 im = static_cast<std::int16_t>(w);
	u32 next = c.npc + 4;
	c.pc = c.npc;
	auto X = [this](u64 v) { return ee ? sx(v) : v & 0xffffffff; };                 // a 32-bit result
	auto S = [this](u64 v) { return ee ? static_cast<s64>(v) : static_cast<s64>(static_cast<s32>(v)); };
	auto W = [r](u32 d, u64 v) { if (d) r[d] = v; };
	auto unknown = [&] { fail("{}: opcode {:08x} at {:08x}", ee ? "EE" : "IOP", w, pc); };
	auto branch = [&] { next = static_cast<u32>(pc + 4 + im * 4); };
	bool skip = false;                              // "likely" branch not taken
	const u32 low_s = static_cast<u32>(r[rs]), low_t = static_cast<u32>(r[rt]);

	if (op == 0) switch (fn) {
		case 0: W(rd, X(low_t << sa)); break;
		case 2: W(rd, X(low_t >> sa)); break;
		case 3: W(rd, X(static_cast<u32>(static_cast<s32>(low_t) >> sa))); break;
		case 4: W(rd, X(low_t << (low_s & 31))); break;
		case 6: W(rd, X(low_t >> (low_s & 31))); break;
		case 7: W(rd, X(static_cast<u32>(static_cast<s32>(low_t) >> (low_s & 31)))); break;
		case 8: next = low_s; break;
		case 9: W(rd, X(pc + 8)); next = low_s; break;
		case 12: c.npc = next; if (!syscall) unknown(); syscall(c); return;
		case 52: if (r[rs] == r[rt]) fail("trap at {:08x}, a division by zero?", pc); break;
		case 15: break;
		case 16: W(rd, c.hi); break;
		case 17: c.hi = r[rs]; break;
		case 18: W(rd, c.lo); break;
		case 19: c.lo = r[rs]; break;
		case 24: case 25: {
			u64 p = fn == 24 ? static_cast<u64>(s64{static_cast<s32>(low_s)} * static_cast<s32>(low_t)) : u64{low_s} * low_t;
			c.lo = X(p); c.hi = X(p >> 32);
			if (ee) W(rd, c.lo);
			break;
		}
		case 26: if (low_t) { s64 a = static_cast<s32>(low_s), b = static_cast<s32>(low_t); c.lo = X(static_cast<u64>(a / b)); c.hi = X(static_cast<u64>(a % b)); } break;
		case 27: if (low_t) { c.lo = X(low_s / low_t); c.hi = X(low_s % low_t); } break;
		case 32: case 33: W(rd, X(r[rs] + r[rt])); break;
		case 34: case 35: W(rd, X(r[rs] - r[rt])); break;
		case 36: W(rd, r[rs] & r[rt]); break;
		case 37: W(rd, r[rs] | r[rt]); break;
		case 38: W(rd, r[rs] ^ r[rt]); break;
		case 39: W(rd, ee ? ~(r[rs] | r[rt]) : ~(r[rs] | r[rt]) & 0xffffffff); break;
		case 42: W(rd, S(r[rs]) < S(r[rt])); break;
		case 43: W(rd, r[rs] < r[rt]); break;
		default:
			if (!ee) unknown();
			switch (fn) {
			case 10: if (!r[rt]) W(rd, r[rs]); break;
			case 11: if (r[rt]) W(rd, r[rs]); break;
			case 20: W(rd, r[rt] << (r[rs] & 63)); break;
			case 22: W(rd, r[rt] >> (r[rs] & 63)); break;
			case 23: W(rd, static_cast<u64>(static_cast<s64>(r[rt]) >> (r[rs] & 63))); break;
			case 44: case 45: W(rd, r[rs] + r[rt]); break;
			case 46: case 47: W(rd, r[rs] - r[rt]); break;
			case 56: W(rd, r[rt] << sa); break;
			case 58: W(rd, r[rt] >> sa); break;
			case 59: W(rd, static_cast<u64>(static_cast<s64>(r[rt]) >> sa)); break;
			case 60: W(rd, r[rt] << (sa + 32)); break;
			case 62: W(rd, r[rt] >> (sa + 32)); break;
			case 63: W(rd, static_cast<u64>(static_cast<s64>(r[rt]) >> (sa + 32))); break;
			default: unknown();
			}
	}
	else if (op == 1) {
		if (rt > 3 && rt != 16 && rt != 17) unknown();
		bool taken = (rt & 1) ? S(r[rs]) >= 0 : S(r[rs]) < 0;
		if (rt >= 16) W(31, X(pc + 8));
		if (taken) branch(); else skip = rt == 2 || rt == 3;
	}
	else if (op == 2 || op == 3) {
		if (op == 3) W(31, X(pc + 8));
		next = (pc & 0xf0000000) | (w & 0x3ffffff) << 2;
	}
	else if ((op >= 4 && op <= 7) || (ee && op >= 20 && op <= 23)) {
		bool t[] = { r[rs] == r[rt], r[rs] != r[rt], S(r[rs]) <= 0, S(r[rs]) > 0 };
		if (t[op & 3]) branch(); else skip = op >= 20;
	}
	else if (op == 8 || op == 9) W(rt, X(r[rs] + static_cast<u64>(im)));
	else if (op == 10) W(rt, S(r[rs]) < im);
	else if (op == 11) W(rt, r[rs] < (ee ? static_cast<u64>(im) : static_cast<u32>(im)));
	else if (op == 12) W(rt, r[rs] & (w & 0xffff));
	else if (op == 13) W(rt, r[rs] | (w & 0xffff));
	else if (op == 14) W(rt, r[rs] ^ (w & 0xffff));
	else if (op == 15) W(rt, X(w << 16));
	else if (ee && (op == 24 || op == 25)) W(rt, r[rs] + static_cast<u64>(im));
	else if (op == 16) {
		if (rs == 0) W(rt, sx(rd == 12 ? status : rd == 9 ? count : 0));
		else if (rs == 4 && rd == 12) status = low_t;
		else if (rs == 16 && fn == 0x39) status &= ~0x10000u;
		else if (rs == 16 && fn == 0x38) status |= 0x10000;
		else unknown();
	}
	else if (ee && op == 17) {
		auto F = [&](u32 n) { return std::bit_cast<float>(c.f[n]); };
		auto I = [](float v) { return std::bit_cast<u32>(v); };    // PS2 floats are not quite IEEE; good enough for plain numbers
		if (rs == 0) W(rt, sx(c.f[rd]));
		else if (rs == 2) W(rt, sx(c.fcr));
		else if (rs == 4) c.f[rd] = low_t;
		else if (rs == 6) c.fcr = low_t;
		else if (rs == 8 && rt < 4) { if ((rt & 1) == c.condition) branch(); else skip = rt & 2; }
		else if (rs == 20 && fn == 0x20) c.f[sa] = I(static_cast<float>(static_cast<s32>(c.f[rd])));
		else if (rs == 16) switch (fn) {
			case 0: c.f[sa] = I(F(rd) + F(rt)); break;
			case 1: c.f[sa] = I(F(rd) - F(rt)); break;
			case 2: c.f[sa] = I(F(rd) * F(rt)); break;
			case 3: c.f[sa] = I(F(rt) != 0 ? F(rd) / F(rt) : 0); break;
			case 4: c.f[sa] = I(std::sqrt(F(rt))); break;
			case 5: c.f[sa] = c.f[rd] & 0x7fffffff; break;
			case 6: c.f[sa] = c.f[rd]; break;
			case 7: c.f[sa] = c.f[rd] ^ 0x80000000; break;
			case 0x24: c.f[sa] = static_cast<u32>(static_cast<s32>(F(rd))); break;
			case 0x32: c.condition = F(rd) == F(rt); break;
			case 0x34: c.condition = F(rd) < F(rt); break;
			case 0x36: c.condition = F(rd) <= F(rt); break;
			default: unknown();
		}
		else unknown();
	}
	else if (ee && op == 28) {
		u128 A = u128{c.h[rs]} << 64 | r[rs], B = u128{c.h[rt]} << 64 | r[rt], v = 0;
		constexpr u128 L = ~u64{0};
		auto halves = [](u64 x) { return (x & 0xffff) * 0x0001000100010001; };
		bool wide = true;
		switch (fn) {
		case 0: case 1: {
			u64 p = fn == 0 ? static_cast<u64>(s64{static_cast<s32>(low_s)} * static_cast<s32>(low_t)) : u64{low_s} * low_t;
			p += (c.hi & 0xffffffff) << 32 | (c.lo & 0xffffffff);
			c.lo = X(p); c.hi = X(p >> 32);
			W(rd, c.lo);
			wide = false;
			break;
		}
		case 16: W(rd, c.hi1); wide = false; break;
		case 17: c.hi1 = r[rs]; wide = false; break;
		case 18: W(rd, c.lo1); wide = false; break;
		case 19: c.lo1 = r[rs]; wide = false; break;
		// The rest is only used by the reference patch.
		case 8:
			if (sa != 9) unknown();
			for (int i = 0; i < 16; i++) v |= u128{static_cast<u8>(static_cast<u8>(A >> 8 * i) - static_cast<u8>(B >> 8 * i))} << 8 * i;
			break;
		case 9:
			if (sa == 14) v = (B & L) | (A & L) << 64;
			else if (sa == 18) v = A & B;
			else if (sa == 19) v = A ^ B;
			else unknown();
			break;
		case 0x29:
			if (sa == 14) v = A >> 64 | (B >> 64) << 64;
			else if (sa == 18) v = A | B;
			else if (sa == 19) v = ~(A | B);
			else if (sa == 27) v = u128{halves(static_cast<u64>(B >> 64))} << 64 | halves(static_cast<u64>(B));
			else unknown();
			break;
		default: unknown();
		}
		if (wide && rd) { r[rd] = static_cast<u64>(v); c.h[rd] = static_cast<u64>(v >> 64); }
	}
	else {
		const u32 a = low_s + static_cast<u32>(im), k = a & 3, b = a & ~3u;
		auto G = [&](s64 v) { return ee ? static_cast<u64>(v) : static_cast<u64>(v) & 0xffffffff; };
		switch (op) {
		case 32: W(rt, G(get<std::int8_t>(a))); break;
		case 33: W(rt, G(get<std::int16_t>(a))); break;
		case 35: W(rt, X(get<u32>(a))); break;
		case 36: W(rt, get<u8>(a)); break;
		case 37: W(rt, get<u16>(a)); break;
		case 40: put(a, static_cast<u8>(r[rt])); if (a == 0x1000F180 && serial) serial(static_cast<char>(r[rt])); break;
		case 41: put(a, static_cast<u16>(r[rt])); break;
		case 43: put(a, low_t); break;
		case 34: W(rt, X(get<u32>(b) << 8 * (3 - k) | (low_t & ((u64{1} << 8 * (3 - k)) - 1)))); break;
		case 38: W(rt, X(get<u32>(b) >> 8 * k | (low_t & ~(0xffffffffu >> 8 * k)))); break;
		case 42: put(b, low_t >> 8 * (3 - k) | (get<u32>(b) & ~(0xffffffffu >> 8 * (3 - k)))); break;
		case 46: put(b, static_cast<u32>(low_t << 8 * k | (get<u32>(b) & ((u64{1} << 8 * k) - 1)))); break;
		default:
			if (!ee) unknown();
			switch (op) {
			case 39: W(rt, get<u32>(a)); break;
			case 55: W(rt, get<u64>(a)); break;
			case 63: put(a, r[rt]); break;
			case 30: { u128 v = get<u128>(a & ~15u); if (rt) { r[rt] = static_cast<u64>(v); c.h[rt] = static_cast<u64>(v >> 64); } break; }
			case 31:
				if (a & 15) fail("EE: sq to {:08x} at {:08x} would go to another address", a, pc);
				put(a, u128{c.h[rt]} << 64 | r[rt]);
				break;
			case 49: c.f[rt] = get<u32>(a); break;
			case 57: put(a, c.f[rt]); break;
			case 47: break;
			default: unknown();
			}
		}
	}
	if (skip) { c.pc = c.npc + 4; c.npc = c.pc + 4; }
	else c.npc = next;
}

// ---- the machine ------------------------------------------------------------------
Machine::Machine(fs::path folder) : host(std::move(folder)) {}   // callbacks are set in run()
void Machine::print(const std::string &s) { log += s; if (verbose) std::cout << s; }
fs::path Machine::host_path(std::string p) const
{
	p = p.substr(p.find(':') + 1);
	std::ranges::replace(p, '\\', '/');
	return host / p.substr(std::min(p.size(), p.find_first_not_of('/')));
}
u32 Machine::allocate(u32 size, u32 align)
{
	u32 a = (heap + align - 1) & ~(align - 1);
	heap = a + size;
	if (heap >= 0x1f0000) fail("the simulated IOP is out of memory");
	return a;
}
Thread &Machine::start_thread(u32 pc, u32 sp, int priority)
{
	ee_threads.push_back(std::make_unique<Thread>(pc, sp, priority, static_cast<int>(ee_threads.size()) + 1));
	return *ee_threads.back();
}
Thread &Machine::iop_thread(u32 pc, u32 stack, int priority)
{
	iop_threads.push_back(std::make_unique<Thread>(pc, allocate(stack, 16) + stack - 32, priority, static_cast<int>(iop_threads.size()) + 1));
	iop_threads.back()->state = Thread::Dormant;
	return *iop_threads.back();
}
void Machine::load_elf(const fs::path &p)
{
	Elf e(load(p));
	for (auto &s : e.segments) if (s.type == 1) std::memcpy(&ee.memory.at(s.address), &e.data.at(s.offset), s.file_size);
	auto &t = start_thread(e.entry, 0x1fe0000, 1);
	t.stack = 0x1f00000;
	t.stack_size = 0x100000;
	ee.set_word(0x200, 0x3C1A8000);               // how the kernel's code for interrupts begins: lui $k0, 0x8000
	ee.set_word(0x204, 0x7F5D0000 | SAVED_SP);    // sq $sp, SAVED_SP($k0)
	t.r[28] = 0x7f0000;
	t.r[4] = 1;
}
void Machine::apply_pnach(const fs::path &p)
{
	static const std::regex line(R"((?:^|\n)\s*patch=0,EE,([0-9A-Fa-f]{8}),word,([0-9A-Fa-f]{8}))");
	std::string s = load_text(p);
	for (std::sregex_iterator i(s.begin(), s.end(), line), end; i != end; ++i)
		ee.set_word(static_cast<u32>(std::stoul((*i)[1], nullptr, 16)), static_cast<u32>(std::stoul((*i)[2], nullptr, 16)));
}

u32 Machine::load_irx(const Bytes &data)
{
	Elf e(data);
	auto p = std::ranges::find(e.segments, 1u, &Elf::Segment::type);
	if (p == e.segments.end()) fail("not an IRX");
	const u32 base = allocate(p->memory_size);
	std::fill_n(&iop.memory[base], p->memory_size, u8{0});
	std::copy_n(&data[p->offset], p->file_size, &iop.memory[base]);
	for (auto &s : e.sections) {
		if (s.type != 9) continue;
		std::optional<std::pair<u32, u32>> high;
		for (u32 i = 0; i < s.size; i += 8) {
			u32 a = base + at<u32>(data, s.offset + i), type = at<u32>(data, s.offset + i + 4) & 255, w = iop.word(a);
			switch (type) {
			case 2: w += base; break;
			case 4: w = (w & ~0x3ffffffu) | ((w + (base >> 2)) & 0x3ffffff); break;
			case 5: if (high) fail("two HI16 relocations in a row"); high = { a, w }; continue;
			case 6: {
				if (!high) fail("LO16 relocation without HI16");
				u32 v = (high->second << 16) + static_cast<u32>(static_cast<std::int16_t>(w)) + base;
				iop.set_word(high->first, (high->second & ~0xffffu) | ((v + 0x8000) >> 16));
				w = (w & ~0xffffu) | (v & 0xffff);
				high.reset();
				break;
			}
			default: fail("IRX relocation type {}", type);
			}
			iop.set_word(a, w);
		}
		if (high) fail("HI16 relocation without LO16");
	}
	for (u32 a = base; a + 20 < base + p->file_size; a += 4) {
		if (iop.word(a) != 0x41e00000) continue;
		std::string name(reinterpret_cast<const char *>(&iop.memory[a + 12]), 8);
		name = name.c_str();
		for (u32 q = a + 20; iop.word(q); q += 8) {
			u32 code = iop.word(q + 4), n = code & 0xffff;
			if (iop.word(q) != 0x3e00008 || code >> 16 != 0x2400) fail("damaged import table for {}", name);
			if (auto l = libraries.find(name); l != libraries.end())
				iop.set_word(q, 0x08000000 | iop.word(l->second + 20 + 4 * n) >> 2);
			else imports[q] = { name, static_cast<int>(n) };
		}
	}
	if (leftovers && !modules) for (u32 a = base + p->file_size; a < base + p->memory_size; a += 4) iop.set_word(a, 0x140 + a % 1024);
	return base + e.entry;
}
constexpr u32 RETURN = 0x1fff00;                   // a module's start function returns here
int Machine::start_module(Thread &t, const std::string &path, const std::string &args, std::function<void(int, u32)> finished)
{
	fs::path file = host_path(path);
	if (!fs::is_regular_file(file)) return -203;
	u32 entry = load_irx(load(file));
	std::vector<std::string> argv{ path };
	for (std::size_t i = 0; i < args.size(); ) {
		std::string a = args.c_str() + i;
		i += a.size() + 1;
		if (!a.empty()) argv.push_back(a);
	}
	u32 list = allocate(4 * static_cast<u32>(argv.size()) + 4, 4), at = list;
	for (auto &a : argv) {
		u32 p = allocate(static_cast<u32>(a.size()) + 1, 4);
		std::memcpy(&iop.memory[p], a.c_str(), a.size() + 1);
		iop.set_word(at, p);
		at += 4;
	}
	Thread::Call c{ {}, t.pc, t.npc, ++modules, std::move(finished) };
	std::ranges::copy(t.r, c.r);
	t.calls.push_back(std::move(c));
	t.r[4] = argv.size(); t.r[5] = list; t.r[31] = RETURN;
	t.pc = entry; t.npc = entry + 4;
	return 0;
}

std::string Machine::format(const Cpu &m, const std::string &f, std::vector<u32> args) const
{
	static const std::regex spec(R"(%([0-]?)(\d*)([a-zA-Z%]))");
	std::string out;
	std::size_t from = 0, n = 0;
	for (std::sregex_iterator i(f.begin(), f.end(), spec), end; i != end; ++i) {
		out += f.substr(from, static_cast<std::size_t>(i->position()) - from);
		from = static_cast<std::size_t>(i->position() + i->length());
		char kind = (*i)[3].str()[0];
		if (kind == '%') { out += '%'; continue; }
		u32 v = n < args.size() ? args[n] : 0;
		n++;
		std::string s = kind == 's' ? (v ? m.string(v) : "(null)") : kind == 'd' ? std::to_string(static_cast<s32>(v)) :
			kind == 'x' ? std::format("{:x}", v) : kind == 'X' ? std::format("{:X}", v) : kind == 'c' ? std::string(1, static_cast<char>(v)) : std::to_string(v);
		std::size_t width = (*i)[2].length() ? std::stoul((*i)[2]) : 0;
		if (s.size() < width) s = (*i)[1] == "-" ? s + std::string(width - s.size(), ' ') : std::string(width - s.size(), (*i)[1] == "0" ? '0' : ' ') + s;
		out += s;
	}
	return out + f.substr(from);
}

void Machine::iop_step(Thread &t)
{
	if (t.pc == RETURN) {
		if (t.calls.empty()) { t.state = Thread::Dormant; return; }
		u32 result = static_cast<u32>(t.r[2]);
		Thread::Call c = std::move(t.calls.back());
		t.calls.pop_back();
		std::ranges::copy(c.r, t.r);
		t.pc = c.pc; t.npc = c.npc;
		c.done(c.module, result);
		return;
	}
	auto found = imports.find(t.pc);
	if (found == imports.end()) { iop.step(t); return; }
	const std::string &library = found->second.library;
	const int n = found->second.number;
	const u32 pc = t.pc, a[4] = { static_cast<u32>(t.r[4]), static_cast<u32>(t.r[5]), static_cast<u32>(t.r[6]), static_cast<u32>(t.r[7]) };
	u32 result = 0;
	t.pc = static_cast<u32>(t.r[31]); t.npc = t.pc + 4;
	for (u32 i = 1; i < 26; i++) if (i < 16 || i > 23) t.r[i] = 0xDEAD0000 | i;
	auto thread = [&](u32 id) -> Thread & { return *iop_threads.at(id - 1); };
	auto is = [&](std::string_view l, int number) { return library == l && n == number; };
	auto memory = [&](u32 p) { return &iop.memory.at(p & 0x1fffffff); };
	auto text = [&](u32 p) { return reinterpret_cast<char *>(memory(p)); };

	if (is("loadcore", 5)) iop.flush_data();
	else if (is("loadcore", 6)) libraries[std::string(text(a[0] + 12), strnlen(text(a[0] + 12), 8))] = a[0];
	else if (is("thbase", 4)) {
		u32 function = iop.word(a[0] + 8), stack = iop.word(a[0] + 12), priority = iop.word(a[0] + 16);
		if (iop.word(a[0]) != 0x2000000 || priority < 1 || priority > 126) fail("CreateThread with bad parameters");
		result = static_cast<u32>(iop_thread(function, stack, static_cast<int>(priority)).id);
	}
	else if (is("thbase", 6)) { Thread &x = thread(a[0]); if (x.state != Thread::Dormant) fail("StartThread on a running thread"); x.pc = x.entry; x.npc = x.pc + 4; x.r[4] = a[1]; x.r[31] = RETURN; ready(x); }
	else if (is("thbase", 9)) t.state = Thread::Dead;
	else if (is("thbase", 20)) result = static_cast<u32>(t.id);
	else if (is("thbase", 24)) { if (t.wakeups) t.wakeups--; else t.state = Thread::Sleeping; }
	else if (is("thbase", 25)) { Thread &x = thread(a[0]); if (x.state == Thread::Sleeping) ready(x); else x.wakeups++; }
	else if (is("thbase", 33)) { t.state = Thread::Delayed; t.wait = ee.count + u64{std::max(100u, a[0])} * 295; }
	else if (is("thsemap", 4)) { iop_semaphores.push_back({ static_cast<int>(iop.word(a[0] + 8)), static_cast<int>(iop.word(a[0] + 12)) }); result = static_cast<u32>(iop_semaphores.size() - 1); }
	else if (is("thsemap", 6)) {
		auto w = std::ranges::find_if(iop_threads, [&](auto &x) { return x->state == Thread::Waiting && x->wait == a[0]; });
		if (w != iop_threads.end()) ready(**w);
		else if (auto &s = iop_semaphores.at(a[0]); ++s.count > s.limit) fail("semaphore over its limit");
	}
	else if (is("thsemap", 8)) { if (auto &s = iop_semaphores.at(a[0]); s.count) s.count--; else { t.state = Thread::Waiting; t.wait = a[0]; } }
	else if (library == "intrman") {}
	else if (is("sysmem", 4)) {                       // AllocSysMemory: real memory holds leftovers
		if (a[1] > free_memory()) result = 0;
		else {
			const u32 before = heap;
			result = allocate(a[1]);
			blocks[result] = { before, heap, false };
		}
		if (result) for (u32 i = 0; i < a[1]; i++) iop.memory.at(result + i) = 0xCC;
	}
	else if (is("sysmem", 7) || is("sysmem", 8)) result = free_memory();
	else if (is("sysmem", 5)) {                       // FreeSysMemory: only what is on top can be used again
		if (!blocks.contains(a[0]) || blocks[a[0]].freed) fail("FreeSysMemory: {:x} is not allocated", a[0]);
		std::fill(&iop.memory.at(a[0]), &iop.memory.at(blocks[a[0]].end - 1) + 1, u8{0xDD});
		blocks[a[0]].freed = true;
		while (!blocks.empty() && blocks.rbegin()->second.freed && blocks.rbegin()->second.end == heap) {
			heap = blocks.rbegin()->second.before;
			blocks.erase(std::prev(blocks.end()));
		}
	}
	else if (is("sifman", 29)) result = 1;
	else if (is("sifman", 7)) {
		u32 from = iop.word(a[0]), to = iop.word(a[0] + 4), size = iop.word(a[0] + 8);
		if (from % 4 || to % 16 || size % 16) fail("SetDma with unaligned addresses");
		std::copy_n(memory(from), size, &ee.memory.at(to));
		result = 1;
	}
	else if (is("sifman", 8)) result = ~0u;
	else if (is("modload", 7)) {
		std::string args = a[1] ? std::string(text(a[2]), a[1]) : "";
		int e = start_module(t, text(a[0]), args, [this, &t, where = a[3]](int id, u32 v) { iop.set_word(where & 0x1fffffff, v); t.r[2] = static_cast<u32>(id); });
		if (!e) return;
		result = static_cast<u32>(e);
	}
	else if (is("ioman", 4)) {
		std::string p = text(a[0]);
		if (!p.starts_with("host:")) fail("open: {}", p);
		if (a[1] & 2) {                              // for writing
			File f{ {}, 0, host_path(p) };
			if (!fs::is_directory(f.save_to.parent_path())) result = static_cast<u32>(-2);
			else { files[next_file] = f; result = static_cast<u32>(next_file++); }
		}
		else if (fs::is_regular_file(host_path(p))) { files[next_file] = { load(host_path(p)), 0, {} }; result = static_cast<u32>(next_file++); }
		else result = static_cast<u32>(-2);
	}
	else if (is("ioman", 8)) {
		File &f = files.at(static_cast<int>(a[0]));
		const std::size_t from = a[2] == 0 ? 0 : a[2] == 1 ? f.at : f.data.size();
		result = static_cast<u32>(f.at = std::min(f.data.size(), from + a[1]));
	}
	else if (is("ioman", 5)) {
		if (File &f = files.at(static_cast<int>(a[0])); !f.save_to.empty()) save(f.save_to, f.data);
		files.erase(static_cast<int>(a[0]));
	}
	else if (is("ioman", 7)) {
		File &f = files.at(static_cast<int>(a[0]));
		f.data.insert(f.data.end(), memory(a[1]), memory(a[1]) + a[2]);
		result = a[2];
	}
	else if (is("ioman", 11)) { std::error_code none; fs::create_directory(host_path(text(a[0])), none); }
	else if (is("ioman", 6)) {
		File &f = files.at(static_cast<int>(a[0]));
		std::size_t size = std::min<std::size_t>(a[2], f.data.size() - f.at);
		std::copy_n(f.data.begin() + static_cast<long>(f.at), size, memory(a[1]));
		f.at += size;
		result = static_cast<u32>(size);
	}
	else if (is("stdio", 4)) {
		std::vector<u32> args{ a[1], a[2], a[3] };
		for (u32 i = 0; i < 6; i++) args.push_back(iop.word((static_cast<u32>(t.r[29]) & 0x1fffffff) + 16 + 4 * i));
		print(format(iop, text(a[0]), args));
	}
	else if (library == "sysclib") switch (n) {
		case 11: result = static_cast<u32>(std::memcmp(memory(a[0]), memory(a[1]), a[2])); break;
		case 12: std::memmove(memory(a[0]), memory(a[1]), a[2]); result = a[0]; break;
		case 14: std::memset(memory(a[0]), static_cast<int>(a[1] & 255), a[2]); result = a[0]; break;
		case 19: {
			std::vector<u32> args{ a[2], a[3] };
			for (u32 i = 0; i < 6; i++) args.push_back(iop.word((static_cast<u32>(t.r[29]) & 0x1fffffff) + 16 + 4 * i));
			std::string made = format(iop, text(a[1]), args);
			std::strcpy(text(a[0]), made.c_str());
			result = static_cast<u32>(made.size());
			break;
		}
		case 20: std::strcat(text(a[0]), text(a[1])); result = a[0]; break;
		case 21: { const char *s = text(a[0]), *p = std::strchr(s, static_cast<char>(a[1])); result = p && a[1] & 255 ? a[0] + static_cast<u32>(p - s) : 0; break; }
		case 22: result = static_cast<u32>(std::strcmp(text(a[0]), text(a[1]))); break;
		case 23: std::strcpy(text(a[0]), text(a[1])); result = a[0]; break;
		case 27: result = static_cast<u32>(std::strlen(text(a[0]))); break;
		case 29: result = static_cast<u32>(std::strncmp(text(a[0]), text(a[1]), a[2])); break;
		default: fail("the simulator has no sysclib function {}", n);
	}
	else fail("the simulator has no {} function {} (called at {:x})", library, n, pc);
	t.r[2] = result;
}

void Machine::ee_syscall(Thread &c)
{
	const s32 n = static_cast<s32>(c.r[3]);
	u64 a[8];
	std::copy_n(c.r + 4, 8, a);
	const u32 a0 = static_cast<u32>(a[0]);
	auto word = [&](u32 i) { return ee.get<u32>(a0 + 4 * i); };
	u64 result = 0;
	for (int i = 1; i < 26; i++) if (i < 16 || i > 23) c.r[i] = c.h[i] = TRASH;
	c.lo = c.hi = c.lo1 = c.hi1 = TRASH;
	switch (n) {
	case 0x64: if (a0 == 2) ee.flush_instructions(); break;
	case 0x20: {
		u32 stack = word(2);
		if (stack % 16) fail("CreateThread: unaligned stack");
		Thread &t = start_thread(word(1), stack + word(3) - 64, static_cast<int>(word(5)));
		t.r[28] = word(4);
		t.stack = stack;
		t.stack_size = word(3);
		t.state = Thread::Dormant;
		result = static_cast<u64>(t.id);
		break;
	}
	case 0x22: ee_threads.at(a0 - 1)->r[4] = a[1]; ee_threads.at(a0 - 1)->state = Thread::Ready; break;
	case 0x40: ee_semaphores.push_back({ static_cast<int>(word(2)), static_cast<int>(word(1)) }); result = ee_semaphores.size() - 1; break;
	case 0x42: case -0x43: {
		auto w = std::ranges::find_if(ee_threads, [&](auto &x) { return x->state == Thread::Waiting && x->wait == a0; });
		if (w != ee_threads.end()) (*w)->state = Thread::Ready;
		else if (auto &s = ee_semaphores.at(a0); s.count < s.limit) s.count++;
		break;
	}
	case 0x44: if (auto &s = ee_semaphores.at(a0); s.count) s.count--; else { c.state = Thread::Waiting; c.wait = a0; } result = a0; break;
	case 0x10: interrupts.emplace_back(a0, static_cast<u32>(a[1])); result = 1; break;
	case 0x14: interrupts_on |= 1u << a0; break;
	case -0x2f: result = interrupted ? static_cast<u64>(interrupted->id) : 0; break;
	case -0x31: {
		const Thread &t = *ee_threads.at(a0 - 1);
		const u32 status[12] = { 1, t.entry, t.stack, t.stack_size, static_cast<u32>(t.r[28]) };
		for (u32 i = 0; i < 12; i++) ee.put(static_cast<u32>(a[1]) + 4 * i, status[i]);
		break;
	}
	case 0x7fff: done = true; c.state = Thread::Dead; break;
	default:
		if (n >= 0x4000) {
			for (int i = 0; i < 20; i++) c.f[i] = 0x7fdead00u | static_cast<u32>(i);
			if (!game_function(c, n - 0x4000, a, result)) return;
		}
		else if (reference) result = n == 0x3d || n == 0x3e ? 0x1f00000 : 0;   // the original patch's C runtime (heap end)
		else fail("EE system call {:#x} from {:08x}", n, c.pc);
	}
	c.r[2] = sx(result);
}
bool Machine::game_function(Thread &c, int id, const u64 *a, u64 &result)
{
	std::string name = names.at(id);
	u32 v[8];
	for (int i = 0; i < 8; i++) v[i] = static_cast<u32>(a[i]);
	auto number = [](u32 x) { return std::to_string(x); };
	if (name == "load_file_init") { rpc_ready = true; return true; }
	if (name == "load_module" || name == "call_rpc") {
		const bool rpc = name == "call_rpc";       // LOADFILE's function 0
		const u32 answer = v[5];
		if (rpc) {
			if (!rpc_ready || v[1] || v[4] != 512 || v[3] % 64) fail("bad request to LOADFILE");
			u32 packet = v[3];
			v[0] = packet + 8; v[1] = ee.word(packet + 4); v[2] = packet + 260; v[4] = 0;
		}
		if (internal_loader && !reference) {       // the original patch loses these two arguments
			ee.put(v[3], u32{0});
			if (v[4]) fail("bad load mode");
		}
		std::string path = ee.string(v[0]), args = v[1] ? std::string(reinterpret_cast<const char *>(&ee.memory.at(v[2])), v[1]) : "";
		calls.push_back({ "load_module", { path, args.c_str() } });
		if (!path.starts_with("host:irxme")) { result = 77; return true; }
		Thread &t = iop_thread(0, 0x1000, 8);
		c.state = Thread::Remote;
		ready(t);
		t.pc = t.npc = RETURN;
		int e = start_module(t, path, args, [this, &c, &t, rpc, answer](int module, u32) { if (rpc) ee.put(answer, static_cast<u32>(module)); c.r[2] = rpc ? 0 : static_cast<u64>(module); c.state = Thread::Ready; t.state = Thread::Dead; });
		if (!e) return false;
		c.state = Thread::Ready;
		t.state = Thread::Dead;
		if (rpc) ee.put(answer, static_cast<u32>(e));
		result = rpc ? 0 : static_cast<u64>(s64{e});
		return true;
	}
	if (name == "printf") { print("EE:" + format(ee, ee.string(v[0]), { v + 1, v + 8 })); return true; }
	if (name == "exists") { result = fs::is_regular_file(host_path(ee.string(v[0]))); return true; }
	if (name == "check") { calls.push_back({ name, { ee.string(v[0]), std::to_string(static_cast<s32>(v[1])) } }); return true; }
	calls.push_back({ name, { string_functions.contains(name) ? ee.string(v[0]) : number(v[0]), number(v[1]), number(v[2]) } });
	result = 0x100 + calls.size();
	return true;
}

void Machine::interrupt(Thread *stopped)
{
	const u32 sp = stopped ? static_cast<u32>(stopped->r[29]) : 0x80018000;
	ee.set_word(SAVED_SP, sp);
	interrupted = stopped;
	for (auto [cause, handler] : interrupts) {
		if (cause != 2) continue;
		Thread t(handler, 0x1ff0000, -1, 0);
		t.r[4] = 2;
		t.r[31] = 0x1fffff0;
		u32 saved = ee.status;
		ee.status = (ee.status & ~0x18u) | 0x10;        // handlers run in user mode too, so the kernel's memory is out of reach. PCSX2 doesn't check that
		for (int k = 0; t.pc != 0x1fffff0; k++) { if (k > 500) fail("the interrupt handler doesn't return"); ee.step(t); }
		ee.status = saved;
	}
	if (!stopped) return;                         // the kernel saves the registers of a thread below its $sp when another one takes over
	for (auto &x : ee_threads)
		if (x->state == Thread::Ready && x->priority < stopped->priority && (sp % 16 || sp < 0x80280 || sp > 0x2000000)) fail("thread switch at {:08x} while $sp is {:08x}", stopped->pc, sp);
}
void Machine::run(u64 limit, const std::function<bool(Machine &)> &until)
{
	ee.serial = [this](char c) { print(std::string(1, c)); };
	ee.iop = &iop;
	ee.bus = &iop.memory;                          // here, because a Machine can be moved
	ee.syscall = [this](Thread &t) { ee_syscall(t); };
	constexpr u64 VBLANK = 400000;
	u64 next = VBLANK;
	done = false;
	for (u64 n = 0; !done; n += 48) {
		Thread *t = nullptr;
		for (auto &x : ee_threads) if (x->state == Thread::Ready && (!t || x->priority < t->priority)) t = x.get();
		for (int i = 0; i < 48; i++) {
			if (t && t->state == Thread::Ready) { if (before_step) before_step(*t); ee.step(*t); }
			else ee.count += 8;
		}
		if (ee.count >= next && ee.status & 0x10000) {
			next = ee.count + VBLANK;
			if (interrupts_on & 4) interrupt(t);
		}
		for (auto &x : iop_threads) if (x->state == Thread::Delayed && x->wait <= ee.count) ready(*x);
		for (int i = 0; i < 48; i++) {
			Thread *x = nullptr;
			for (auto &y : iop_threads)
				if (y->state == Thread::Ready && (!x || std::pair(y->priority, y->order) < std::pair(x->priority, x->order))) x = y.get();
			if (!x) break;
			for (int k = 0; k < 8 && x->state == Thread::Ready; k++) iop_step(*x);
		}
		if (n > limit) {
			std::string s;
			for (auto &x : ee_threads) s += std::format(" EE {:08x}:{}", x->pc, static_cast<int>(x->state));
			for (auto &x : iop_threads) s += std::format(" IOP {:x}:{}", x->pc, static_cast<int>(x->state));
			fail("the simulation did not finish:{}", s);
		}
		if (until && until(*this)) return;
	}
}
void Machine::reboot_iop()
{
	for (auto &t : iop_threads) t->state = Thread::Dead;
	std::ranges::fill(iop.memory, u8{0});
}
