// Shared by the EE agent, the IOP core and the simulator.
#pragma once

namespace irxme {

constexpr unsigned int MAGIC = 0x4D585249;        // "IRXM"
constexpr unsigned int PROTOCOL = 1;

constexpr int HOOK_CHANNELS = 4;                  // simultaneous IOP callbacks
constexpr int CHANNELS = 1 + HOOK_CHANNELS;       // channel 0 = agent
// The hook table starts with one part inside the agent and grows by one at a time,
// from the memory for plugins. Each brings room for more hooked calls in progress.
constexpr int HOOKS_PER_PART = 32;
constexpr unsigned int HOOK_SIZE = 112;           // of a hook on the EE
constexpr unsigned int SLOT_SIZE = 4096;          // of a hooked call in progress
constexpr int FIRST_SLOTS = 8, SLOTS_PER_PART = 4;
constexpr int MAX_PATTERN = 32;
constexpr int FILE_REQUESTS = 8;                  // from plugins in main RAM, waiting at the same time

enum HookFlag : unsigned int {
	HOOK_PRE = 1,                                 // callback before the original function
	HOOK_POST = 2,                                // callback after it returned
	HOOK_MID = 4,                                 // arbitrary instruction, all registers
	HOOK_NATIVE = 8,                              // EE code, no IOP round trip
};
enum Event : unsigned int { EV_PRE = 1, EV_POST, EV_FRAME };

// The upper half is a sanity tag.
enum Op : unsigned int {
	OP_READ = 0x50330001,                         // a0=ee a1=iop a2=len
	OP_WRITE,                                     // a0=ee a1=iop a2=len a3=flush icache
	OP_READSTR,                                   // a0=ee a1=iop a2=max -> r0=strlen
	OP_CALL,                                      // a0=func a1..8 int a9..16 fp a17..24 stack
	OP_HOOK,                                      // a0=id a1=addr a2=flags a3=native fn a4=slot for original
	OP_UNHOOK,                                    // a0=id
	OP_FILL,                                      // a0=ee a1=byte a2=len
	OP_FIND,                                      // a0=from a1=to a2=iop {word, mask}[] a3=count -> r0=ee or 0
	OP_FORGET,                                    // a0=from a1=to: replaced area. Gives up hooks whose place holds other code now
	OP_GONE,                                      // a0=first id -> r0: bit for each of 32 hooks that is not in use
	OP_GROW,                                      // a0=memory for another part of the hook table a1=number of slots behind it
	OP_RELOCATE,                                  // a0=image a1=iop RamRelocation[] a2=count
	OP_PLACE,                                     // a0=list of patches in EE memory or 0. Also flushes the caches
	OP_ATTACH,                                    // a0=RamInfo of a plugin that is ready to run
	OP_PUBLISH,                                   // a0=ee name, which stays there a1=ee address
	OP_PUBLISHED,                                 // a0=iop name -> r0=ee address or 0
};

// Every API call returns these as negative ints.
enum Error : int {
	ERR_FAULT = -0x7001,                          // address is not mapped EE memory
	ERR_RELOC = -0x7002,                          // first two instructions can't be moved
	ERR_LINK = -0x7003,                           // EE side is gone
	ERR_ARG = -0x7004,
	ERR_FULL = -0x7005,                           // out of hooks / memory
	ERR_BUSY = -0x7006,                           // someone hooked on top, hook only muted. Or the name is taken
};

constexpr unsigned int FRAME_SCRATCH = 512;
constexpr unsigned int FRAME_SCRATCH_OFFSET = 704; // checked against the EE frame layout

struct Channel {
	volatile unsigned int ev_seq;                 // EE  : event posted
	volatile unsigned int ev_done;                // IOP : event finished
	volatile unsigned int ev_kind, ev_hook, ev_frame;
	volatile unsigned int cookie;                 // survives PRE -> POST
	volatile unsigned int skip;                   // IOP : don't run the original
	volatile unsigned int scratch;                // bytes used in frame scratch
	volatile unsigned int rq_seq;                 // IOP : request posted
	volatile unsigned int rq_ack;                 // EE  : request completed
	volatile unsigned int op;
	volatile unsigned int r[3];                   // r0=status/v0 r1=v1 r2=f0
	volatile unsigned int a[26];
	volatile unsigned int gpr[32];
	volatile unsigned int fpr[32];
};

struct Mailbox {
	volatile unsigned int magic;
	volatile unsigned int dead;                   // EE gave up on us
	volatile unsigned int boot_done;              // IOP: plugins are loaded
	volatile unsigned int frame_on;               // IOP: wants vblank callbacks
	volatile unsigned int vblank;                 // EE : counter
	volatile unsigned int dropped;                // EE : events lost (all channels busy)
	volatile unsigned int alive;                  // EE : agent runs, plugins may start
	volatile unsigned int missed;                 // EE : hooked calls that ran without callbacks, no slot was free
	volatile unsigned int file_posted, file_done; // EE, IOP: counters
	volatile unsigned int file[FILE_REQUESTS];    // EE : addresses of FileRequest
	Channel ch[CHANNELS];
};

struct AgentHeader {                              // first words of the agent
	unsigned int magic, entry, mbox_iop, version;
};

} // namespace irxme
