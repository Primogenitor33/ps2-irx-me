// Co-simulation of the EE (R5900 subset) and IOP (R3000), good enough to run the
// real loader pnach, irxme.irx and plugins without a BIOS or the game.
//
// What it models: both CPUs, thread priorities, DelayThread/semaphores, vblank
// interrupts, IRX relocation + import linking, host: files, and an EE
// instruction cache that goes stale unless FlushCache is called. Kernel calls
// and game functions trash every caller-saved register. IOP RAM is only visible
// to the EE in kernel mode.
// What it does not model: the real kernels, SIF timing, PCSX2 itself.
#pragma once
#include "util.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>

using u128 = unsigned __int128;

struct Thread {
	enum State { Ready, Dormant, Dead, Sleeping, Delayed, Waiting, Remote };
	u64 r[32]{}, h[32]{};                          // h: upper halves of the 128-bit registers
	u32 f[32]{};
	u32 pc, npc, entry, fcr = 0;
	u64 lo = 0, hi = 0, lo1 = 0, hi1 = 0;
	bool condition = false;
	int priority, id;
	State state = Ready;
	u64 wait = 0, order = 0;
	int wakeups = 0;
	u32 stack = 0, stack_size = 0;                 // EE
	struct Call { u64 r[32]; u32 pc, npc; int module; std::function<void(int, u32)> done; };
	std::vector<Call> calls;                       // module start functions in progress
	Thread(u32 start, u32 sp, int prio, int number) : pc(start), npc(start + 4), entry(start), priority(prio), id(number) { r[29] = sp; }
};

class Cpu {
public:
	bool ee;
	std::vector<u8> memory;
	std::vector<u8> *bus = nullptr;                // EE: IOP RAM
	std::vector<u8> scratchpad;
	u32 status;
	u64 count = 0;
	bool loose = false;                            // the original patch stores 8 bytes unaligned; PCSX2 allows it
	std::function<bool()> lossy;                   // PCSX2 drops EE writes while the IOP's cache is isolated
	std::function<void(Thread &)> syscall;
	std::function<void(char)> serial;              // EE: what is sent to the debug port
	alignas(4) u8 port[16] = {};
	std::set<u32> unaligned;                       // where a thread switch would damage $gp

	Cpu(bool is_ee, std::size_t size) : ee(is_ee), memory(size), scratchpad(is_ee ? 0x4000 : 0), status(is_ee ? 0x70010011 : 0),
		cached(is_ee ? size / 64 : 0), lines(is_ee ? size / 4 : 0) {}
	void step(Thread &);
	void flush_instructions() { generation++; }
	template <class T> T get(u32 a) { T v; std::memcpy(&v, address(a, sizeof(T)), sizeof(T)); return v; }
	template <class T> void put(u32 a, T v)
	{
		u8 *p = address(a, sizeof(T));
		if (bus && p >= bus->data() && p < bus->data() + bus->size() && lossy && lossy()) return;
		std::memcpy(p, &v, sizeof(T));
	}
	std::string string(u32 a) const { return reinterpret_cast<const char *>(&memory.at(a & 0x1fffffff)); }
	u32 word(u32 a) const { u32 v; std::memcpy(&v, &memory.at(a), 4); return v; }
	void set_word(u32 a, u32 v) { std::memcpy(&memory.at(a), &v, 4); }
private:
	std::vector<u32> cached, lines;
	u32 generation = 1;
	u8 *address(u32 a, u32 size);
	u32 fetch(u32 pc);
};

struct GameCall {                                  // one call the game made
	std::string name;
	std::vector<std::string> args;
	bool operator==(const GameCall &) const = default;
	std::string text() const { std::string s = name + "("; for (auto &a : args) s += (s.back() == '(' ? "" : ", ") + a; return s + ")"; }
};

class Machine {
public:
	Cpu ee{ true, 0x2000000 }, iop{ false, 0x200000 };
	std::vector<std::unique_ptr<Thread>> ee_threads, iop_threads;
	std::vector<GameCall> calls;
	std::string log;
	std::map<int, std::string> names;              // stand-in functions by number
	std::set<std::string> string_functions;        // those whose first argument is a string
	bool internal_loader = true, reference = false, verbose = false;
	bool rpc_ready = false;
	std::function<void(Thread &)> before_step;     // EE only

	explicit Machine(fs::path host_folder);
	void load_elf(const fs::path &);
	void apply_pnach(const fs::path &);
	Thread &start_thread(u32 pc, u32 sp, int priority);
	void run(u64 limit = 60'000'000, const std::function<bool(Machine &)> &until = {});
	void reboot_iop();
private:
	struct Semaphore { int count, limit; };
	struct Import { std::string library; int number; };
	fs::path host;
	std::vector<Semaphore> ee_semaphores{ {} }, iop_semaphores{ {} };
	std::vector<std::pair<u32, u32>> interrupts;
	u32 interrupts_on = 0;
	const Thread *interrupted = nullptr;
	std::map<std::string, u32> libraries;
	std::unordered_map<u32, Import> imports;
	struct File { Bytes data; std::size_t at; fs::path save_to; };
	std::map<int, File> files;
	struct Block { u32 before, end; bool freed; };
	std::map<u32, Block> blocks;                // from AllocSysMemory
	int next_file = 3, modules = 0;
	u32 heap = 0x30000;
	u32 free_memory() const { return heap + 0x1000 < 0x1f0000 ? 0x1ef000 - heap : 0; }
	u64 sequence = 0;
	bool done = false;

	void print(const std::string &);
	fs::path host_path(std::string) const;
	u32 allocate(u32 size, u32 align = 256);
	u32 load_irx(const Bytes &);
	Thread &iop_thread(u32 pc, u32 stack, int priority);
	void ready(Thread &t) { t.state = Thread::Ready; t.order = ++sequence; }
	int start_module(Thread &, const std::string &path, const std::string &args, std::function<void(int, u32)> done);
	void iop_step(Thread &);
	void ee_syscall(Thread &);
	bool game_function(Thread &, int id, const u64 *a, u64 &result);
	void interrupt(Thread *);
	std::string format(const Cpu &, const std::string &f, std::vector<u32> args) const;
};
