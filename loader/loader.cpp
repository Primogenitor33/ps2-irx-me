// Minimal IRX loader. "./irxme build" turns it into a pnach or a Neutrino config.
//
// 1. The entry function, normally main(), is diverted to loader_entry. We
//    remember the first two instructions of the trigger, a game function that
//    runs once the IOP is ready for modules, and put a jump there.
// 2. When the game first calls the trigger we put its instructions back, ask
//    the IOP to load host:irxme/<id>/irxme.irx, run the EE agent that module
//    uploads, and then start the trigger as if nothing happened.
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

extern "C" void loader_boot()
{
	set_trigger(saved[0], saved[1]);
#ifndef PRELOADED
	using LoadModule = int(const char *path, int arglen, const char *args);
	// The id goes along as an argument: the core refuses to run in another game.
	if (reinterpret_cast<LoadModule *>(game.load_module)("host:irxme/" IRXME_GAME_ID "/irxme.irx", sizeof(IRXME_GAME_ID), IRXME_GAME_ID) < 0)
		return;                                   // no file, or Host Filesystem is off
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
