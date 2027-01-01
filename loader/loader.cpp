// Minimal IRX loader. "./irxme build" turns it into a pnach or a Neutrino config.
//
// 1. The entry function, normally main(), is diverted to loader_entry. We
//    remember the first two instructions of the trigger, a game function that
//    runs once the IOP is ready for modules, and put a jump there.
// 2. When the game first calls the trigger we put its instructions back, ask
//    the IOP to load host:irxme/<id>/irxme.irx, run the EE agent that module
//    uploads, and then start the trigger as if nothing happened.
//
// DISC: the program on a disc image has this in it. There is no host:, so the drivers that make the mods on a
// hard disk or on the disc readable are loaded first, from the disc. Those without work to do don't stay.
//
// PRELOADED: on a console, under Neutrino, the core is already in place and
// Neutrino's patches have done step 1.
#include <irxme/current.hpp>
#include <irxme/protocol.hpp>
using namespace irxme;
using u32 = unsigned int;

#ifdef LATE
constexpr address trigger = game.late_trigger;
#else
constexpr address trigger = game.trigger;
#endif

extern "C" void on_trigger();

static void flush_caches()
{
	for (int what = 0; what <= 2; what += 2) {    // write back data, drop instructions
		register int a0 asm("$4") = what;
		register int v1 asm("$3") = 0x64;
		asm volatile("syscall" : "+r"(a0), "+r"(v1) :: "$2", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12",
		             "$13", "$14", "$15", "$24", "$25", "hi", "lo", "memory");
	}
}
static void set_trigger(u32 first, u32 second)
{
	auto t = reinterpret_cast<volatile u32 *>(trigger);
	t[0] = first;
	t[1] = second;
	flush_caches();
}

#ifdef PRELOADED
static const u32 saved[2] = { game.neutrino.trigger_code[0], game.neutrino.trigger_code[1] };
#else
static u32 saved[2];
extern "C" void loader_install()
{
	auto t = reinterpret_cast<volatile u32 *>(trigger);
	saved[0] = t[0];
	saved[1] = t[1];
	set_trigger(0x08000000 | (reinterpret_cast<u32>(on_trigger) & 0x0FFFFFFF) >> 2, 0);
}
#endif

#ifndef PRELOADED
static int load(const char *path, int arglen, const char *args)
{
	if constexpr (game.load_module != 0)
		return reinterpret_cast<int (*)(const char *, int, const char *)>(game.load_module)(path, arglen, args);
	// LOADFILE's function 0. The memory for plugins is still unused.
	struct Request { int result, arglen; char path[252], args[252]; };
	auto r = reinterpret_cast<Request *>((game.heap() + 63) & ~63u);
	if (reinterpret_cast<int (*)()>(game.load_file.init)() < 0) return -1;
	r->arglen = arglen;
	for (int i = 0; (r->path[i] = path[i]); i++) ;
	for (int i = 0; i < arglen; i++) r->args[i] = args[i];
	using CallRpc = int(address client, int function, int mode, void *send, int sent, void *receive, int received, void *done, void *user);
	if (reinterpret_cast<CallRpc *>(game.load_file.call_rpc)(game.load_file.client, 0, 0, r, sizeof(*r), r, 8, nullptr, nullptr) < 0) return -1;
	return r->result;
}
#endif

extern "C" void loader_boot()
{
	set_trigger(saved[0], saved[1]);
#ifdef DISC
	static const char drivers[][24] = { "cdrom0:\\DEV9.IRX;1", "cdrom0:\\ATAD.IRX;1", "cdrom0:\\HDDFS.IRX;1", "cdrom0:\\DISCFS.IRX;1" };
	for (auto &d : drivers) load(d, sizeof("mods/" IRXME_GAME_ID), "mods/" IRXME_GAME_ID);
#endif
#ifndef PRELOADED
	// The id goes along as an argument: the core refuses to run in another game.
	// Fails if there is no such file, or Host Filesystem is off.
	if (load("host:irxme/" IRXME_GAME_ID "/irxme.irx", sizeof(IRXME_GAME_ID), IRXME_GAME_ID) < 0) return;
#endif
	auto agent = reinterpret_cast<volatile AgentHeader *>(game.agent() | 0x20000000); // uncached
	if (agent->magic != MAGIC) return;
	auto start = reinterpret_cast<void (*)()>(agent->entry);
	flush_caches();
	start();
}

// Entry points keep every argument register, whatever the function's signature.
#define SAVE "addiu $sp, $sp, -80\n sd $4, 0($sp)\n sd $5, 8($sp)\n sd $6, 16($sp)\n sd $7, 24($sp)\n" \
	"sd $8, 32($sp)\n sd $9, 40($sp)\n sd $10, 48($sp)\n sd $11, 56($sp)\n sd $31, 64($sp)\n"
#define RESTORE "ld $4, 0($sp)\n ld $5, 8($sp)\n ld $6, 16($sp)\n ld $7, 24($sp)\n" \
	"ld $8, 32($sp)\n ld $9, 40($sp)\n ld $10, 48($sp)\n ld $11, 56($sp)\n ld $31, 64($sp)\n"

asm(".text\n .set push\n .set noreorder\n .set noat\n .globl on_trigger\n on_trigger:\n" SAVE
    "jal loader_boot\n nop\n" RESTORE "j %0\n addiu $sp, $sp, 80\n .set pop\n" :: "i"(trigger));
#ifndef PRELOADED
asm(".text\n .set push\n .set noreorder\n .set noat\n .globl loader_entry\n loader_entry:\n" SAVE
    "jal loader_install\n nop\n" RESTORE "addiu $sp, $sp, 80\n"
    ".word %0\n j %1\n .word %2\n .set pop\n"            // the two instructions we replaced
    :: "i"(game.entry_code[0]), "i"(game.entry + 8), "i"(game.entry_code[1]));
#endif
