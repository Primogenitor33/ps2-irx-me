// EE agent. Lives in the window the patches reserved, is uploaded by
// irxme.irx, and does on behalf of the IOP what only the EE can do: touch
// game memory, call game functions, and catch hooked calls.
//
// All communication goes through a mailbox in IOP RAM, which the EE can
// address directly. No SIF RPC/CMD is used, so nothing the game registered
// there is disturbed. Built with -G0 and never touches $gp, so game code
// called from here always sees the game's own $gp.
#include <irxme/current.hpp>
#include <irxme/protocol.hpp>
#include <irxme/ram.hpp>
using namespace irxme;

using u8 = unsigned char;
using u32 = unsigned int;
using s32 = int;
using u64 = unsigned long long;
using s64 = long long;

struct q128 { u64 lo, hi; };
struct Frame {                      // a hooked call's complete register set
	q128 gpr[32];
	u64 hilo[4];
	u32 fpr[32];
	u32 fcr31, desc, skip, cookie, used, savesp, pad[2];
	u8 scratch[FRAME_SCRATCH];
};
static_assert(__builtin_offsetof(Frame, scratch) == FRAME_SCRATCH_OFFSET);

// Each active hook owns a slot: private stack at the bottom, frame on top.
constexpr int SLOT_STACK = SLOT_SIZE - sizeof(Frame);
constexpr int ENTRY = 80;           // bytes borrowed from the game's stack, briefly
constexpr int NATIVE = 272;         // the same for native hooks, while they run
static_assert(sizeof(Frame) == 1216);

struct Desc {
	u32 tail;               // how a hook returns to the game
	u32 pass;               // straight to the original
	u32 addr, flags, id, live, orig[2];
	u32 stub[7];            /* what the game jumps to       */
	u32 native;
	u32 tramp[4];           /* moved instructions + return  */
	u32 tailcode[4], passcode[4];
};
static_assert(sizeof(Desc) == HOOK_SIZE);

extern "C" {
void hook_common();
void native_common();
void call_frame(Frame *f, u32 func);
void call_registers(const u32 *in, u32 *out, u32 stack);
void agent_entry();
extern u32 __bss_start[], __bss_end[];
extern volatile AgentHeader header;
u32 free_slot, slot_misses;                  // used from the assembly below
}
// First thing in the image. mbox_iop is filled in by the IRX before the upload.
asm(".section .header, \"aw\"\n .globl header\n header: .word %0, agent_entry, 0, %1\n .text" :: "i"(MAGIC), "i"(PROTOCOL));

// The hook table: a list of parts. The first one is ours, the others are added on demand.
struct Part { Desc *hooks; Part *next; const u8 *slots, *end; };
static Desc first_hooks[HOOKS_PER_PART] __attribute__((aligned(64)));
static u8 slots[FIRST_SLOTS][SLOT_SIZE] __attribute__((aligned(16)));
static Part first_part{ first_hooks, nullptr, slots[0], slots[FIRST_SLOTS] };
static Desc *hook_at(u32 id)
{
	Part *p = &first_part;
	for (; p && id >= HOOKS_PER_PART; id -= HOOKS_PER_PART) p = p->next;
	return p ? &p->hooks[id] : nullptr;
}
static u32 chan_busy, seqs[CHANNELS], ch0_ack;
static volatile u32 dead;
static int vsema;
static u8 agent_stack[0x4000] __attribute__((aligned(16)));

constexpr u32 HZ = 294912000;
static inline u32 clock()
{
	u32 c;
	asm volatile("mfc0 %0, $9" : "=r"(c));
	return c;
}

// ---- system calls -----------------------------------------------------------
enum Syscall { AddIntcHandler = 0x10, EnableIntc = 0x14, CreateThread = 0x20, StartThread = 0x22,
	iGetThreadId = -0x2f, iReferThreadStatus = -0x31, CreateSema = 0x40, iSignalSema = -0x43, WaitSema = 0x44, FlushCache = 0x64 };
static inline int kernel(Syscall number, u32 a = 0, u32 b = 0, u32 c = 0)
{
	register int v1 asm("$3") = number;
	register u32 a0 asm("$4") = a, a1 asm("$5") = b, a2 asm("$6") = c;
	register int v0 asm("$2");
	asm volatile("syscall" : "=r"(v0), "+r"(v1), "+r"(a0), "+r"(a1), "+r"(a2) ::
	             "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "hi", "lo", "memory");
	return v0;
}
static u32 ptr(const volatile void *p) { return reinterpret_cast<u32>(p); }
static u32 ptr(int (*p)(int)) { return reinterpret_cast<u32>(p); }

/* ---- interrupts and kernel mode --------------------------------------- */
static inline u32 irq_off()
{
	u32 st, t;
	asm volatile(".set push\n.set noreorder\n"
		"mfc0 %0, $12\n"
		"1: di\n sync.p\n mfc0 %1, $12\n srl %1, %1, 16\n andi %1, %1, 1\n"
		"bnez %1, 1b\n nop\n.set pop" : "=&r"(st), "=&r"(t) :: "memory");
	return st;
}
static inline void irq_restore(u32 st)
{
	if (st & 0x10000) asm volatile("ei" ::: "memory");
}
static inline u32 kmode_on()
{
	u32 st = irq_off();
	/* clear KSU -> kernel mode; EIE stays off */
	asm volatile("mtc0 %0, $12\n sync.p" :: "r"(st & ~0x10018u) : "memory");
	return st;
}
static inline void kmode_off(u32 st)
{
	asm volatile("sync.l\n mtc0 %0, $12\n sync.p" :: "r"(st & ~0x10000u) : "memory");
	irq_restore(st);
}

static volatile u32 *iop_ram(u32 a) { return reinterpret_cast<volatile u32 *>(a + 0xBC000000); }
static u32 iop_rd(u32 a)
{
	u32 st = kmode_on(), v = *iop_ram(a);
	kmode_off(st);
	return v;
}
/*
 * Writes to IOP RAM can be lost: PCSX2 drops them while the IOP has its cache
 * isolated, i.e. whenever a module load flushes the instruction cache. So
 * every write is read back and repeated until it sticks. Reads are safe.
 */
static void iop_wr(u32 a, u32 v)
{
	volatile u32 *p = iop_ram(a);
	u32 ok;
	do {
		u32 st = kmode_on();
		*p = v;
		asm volatile("sync.l");
		ok = *p == v;
		kmode_off(st);
	} while (!ok);
}
/* Copies in pieces so interrupts are never held off for long. */
static void iop_copy(u32 iop, u32 ee, u32 len, int to_iop)
{
	while (len) {
		u32 n = len > 256 ? 256 : len, i = 0, bad = 0, st = kmode_on();
		volatile u8 *p = (volatile u8 *)iop_ram(iop), *e = (volatile u8 *)ee;
		if (!((iop | ee) & 3))
			for (; i + 4 <= n; i += 4) {
				volatile u32 *pw = (volatile u32 *)(p + i), *ew = (volatile u32 *)(e + i);
				if (to_iop) { u32 v = *ew; *pw = v; bad |= *pw ^ v; }
				else        *ew = *pw;
			}
		for (; i < n; i++) {
			if (to_iop) { u8 v = e[i]; p[i] = v; bad |= p[i] ^ v; }
			else        e[i] = p[i];
		}
		kmode_off(st);
		if (bad) continue; /* lost writes: same piece again */
		iop += n; ee += n; len -= n;
	}
}

#define MB(field)    (header.mbox_iop + __builtin_offsetof(Mailbox, field))
#define CH(c, field) (MB(ch) + (c) * sizeof(Channel) + __builtin_offsetof(Channel, field))

static int link_up()
{
	if (dead) return 0;
	if (iop_rd(MB(magic)) == MAGIC) return 1;
	dead = 1; /* the IOP was rebooted under us: run the game unmodified */
	return 0;
}
static void give_up()
{
	dead = 1;
	iop_wr(MB(dead), 1);
}

/* ---- requests ---------------------------------------------------------- */
static int ee_ok(u32 a, u32 len)
{
	u32 e = a + len;
	if (e < a) return 0;
	return (a >= 0x00080000 && e <= 0x02000000) ||  /* cached RAM      */
	       (a >= 0x20080000 && e <= 0x22000000) ||  /* uncached        */
	       (a >= 0x30100000 && e <= 0x32000000) ||  /* uncached accel. */
	       (a >= 0x70000000 && e <= 0x70004000) ||  /* scratchpad      */
	       (a >= 0x10000000 && e <= 0x14000000);    /* hardware        */
}
static void flush_code() { kernel(FlushCache, 0); kernel(FlushCache, 2); }

/* 0: free to move, 1: jump with delay slot (fine first), 2: branch */
static int insn_kind(u32 w)
{
	u32 op = w >> 26, fn = w & 63;
	if (op == 2 || op == 3) return 1;
	if (op == 0 && (fn == 8 || fn == 9)) return 1;
	if (op == 1) { u32 rt = (w >> 16) & 31; return (rt < 4 || (rt >= 16 && rt < 20)) ? 2 : 0; }
	if ((op >= 4 && op <= 7) || (op >= 20 && op <= 23)) return 2;
	if ((op == 16 || op == 17 || op == 18) && ((w >> 21) & 31) == 8) return 2;
	return 0;
}
static u32 jump_to(u32 a) { return 0x08000000 | (a >> 2 & 0x03ffffff); }
/* hook_jump() sets the lowest bit of the address: go there directly. */
static u32 jump_of(const Desc *d) { return d->flags & HOOK_NATIVE && d->native & 1 ? jump_to(d->native) : jump_to(ptr(d->stub)); }

static int do_hook(u32 id, u32 addr, u32 flags, u32 native, u32 slot)
{
	Desc *d;
	u32 *t = (u32 *)addr, st, n = 0;
	int k0, k1;
	if (!(d = hook_at(id)) || (addr & 3) || !ee_ok(addr, 8) || addr >= 0x02000000) return ERR_ARG;
	if ((flags & HOOK_NATIVE) && (!ee_ok(native, 4) || (slot & 3) || (slot && !ee_ok(slot, 4)))) return ERR_ARG;
	k0 = insn_kind(t[0]); k1 = insn_kind(t[1]);
	/* A jump in the first slot is fine for functions (that is what an
	 * already hooked function looks like), since its delay slot moves too. */
	if (k0 == 2 || k1 || (k0 && (flags & HOOK_MID))) return ERR_RELOC;
	d->addr = addr; d->flags = flags; d->id = id;
	d->orig[0] = d->tramp[0] = t[0];
	d->orig[1] = d->tramp[1] = t[1];
	d->tramp[2] = jump_to(addr + 8);
	d->tramp[3] = 0;
	d->native = native;
	if (flags & HOOK_NATIVE) {
		d->stub[0] = 0x27BD0000 | (-NATIVE & 0xffff);    /* addiu sp, sp, -NATIVE */
		d->stub[1] = 0xFFA10048;                         /* sd    at, 72(sp)       */
		d->stub[2] = 0x3C010000 | ((u32)d >> 16);        /* lui   at, hi(d)        */
		d->stub[3] = jump_to((u32)native_common);
		d->stub[4] = 0x34210000 | ((u32)d & 0xffff);     /* ori   at, at, lo(d)    */
	} else {
		d->stub[0] = 0x27BD0000 | (-ENTRY & 0xffff);     /* addiu sp, sp, -ENTRY */
		d->stub[1] = 0x7FA10000;                         /* sq    at, 0(sp)        */
		d->stub[2] = 0x3C010000 | ((u32)d >> 16);        /* lui   at, hi(d)        */
		d->stub[3] = jump_to((u32)hook_common);
		d->stub[4] = 0x34210000 | ((u32)d & 0xffff);     /* ori   at, at, lo(d)    */
		d->tail = (u32)d->tailcode;
		d->pass = (u32)d->passcode;
		d->passcode[0] = 0x7BA10000;                     /* lq    at, 0(sp)        */
		d->passcode[1] = jump_to(ptr(d->tramp));
		d->passcode[2] = 0x27BD0000 | ENTRY;
		d->tailcode[n++] = 0x7BA10000;
		if (flags & HOOK_MID) {
			d->tailcode[n++] = jump_to(ptr(d->tramp));
			d->tailcode[n++] = 0x27BD0000 | ENTRY;
		} else {
			d->tailcode[n++] = 0x03E00008;               /* jr    ra               */
			d->tailcode[n++] = 0x27BD0000 | ENTRY;
		}
	}
	d->live = 1;
	if ((flags & HOOK_NATIVE) && slot) *(volatile u32 *)slot = (u32)d->tramp; /* before going live */
	flush_code();
	st = irq_off();
	t[1] = 0;
	t[0] = jump_of(d);
	irq_restore(st);
	flush_code();
	return 0;
}
static int do_unhook(u32 id)
{
	Desc *d;
	u32 *t, st, want;
	if (!(d = hook_at(id)) || !d->live) return ERR_ARG;
	t = (u32 *)d->addr;
	want = jump_of(d);
	if (t[0] != want) {
		/* Another hook sits on top and still jumps here. Keep the code,
		 * drop the callbacks. */
		d->flags &= ~(HOOK_PRE | HOOK_POST);
		return ERR_BUSY;
	}
	st = irq_off();
	t[0] = d->orig[0];
	t[1] = d->orig[1];
	irq_restore(st);
	flush_code();
	d->live = 0;
	d->flags &= ~(HOOK_PRE | HOOK_POST);
	return 0;
}

/* The code in [from, to) was replaced. Give up the hooks there, also where the new
 * code is shorter and left an old one standing, and any other that is gone. */
static void do_forget(u32 from, u32 to)
{
	Desc *d, *e;
	u32 i, k;
	for (i = 0; (d = hook_at(i)); i++) {
		if (!d->live) continue;
		int kept = 0;
		for (k = 0; (e = hook_at(k)); k++)       /* hooks can be stacked: any of them at this address will do */
			if (e->live && e->addr == d->addr && *(volatile u32 *)e->addr == jump_of(e)) kept = 1;
		if (d->addr >= from && d->addr < to) kept = 0;
		if (!kept) d->live = 2;                  /* goes below, others may still look for it */
	}
	for (i = 0; (d = hook_at(i)); i++)
		if (d->live == 2) { d->live = 0; d->flags &= ~(HOOK_PRE | HOOK_POST); }
}
static u32 do_gone(u32 first)
{
	u32 i, r = 0;
	Desc *d;
	for (i = 0; i < 32; i++) if (!(d = hook_at(first + i)) || !d->live) r |= 1u << i;
	return r;
}
/* at: a Part, padded to 64 bytes, its hooks, then the slots. */
static int do_grow(u32 at, u32 n)
{
	const u32 table = at + 64, more = (table + HOOKS_PER_PART * HOOK_SIZE + 15) & ~15u;
	Part *part = (Part *)at, *last = &first_part;
	u32 i, st;
	if ((at & 15) || !ee_ok(at, more + n * SLOT_SIZE - at)) return ERR_ARG;
	for (i = at; i < more; i += 4) *(volatile u32 *)i = 0;
	part->hooks = (Desc *)table;
	part->slots = (const u8 *)more;
	part->end = part->slots + n * SLOT_SIZE;
	while (last->next) last = last->next;
	last->next = part;
	st = irq_off();
	for (i = 0; i < n; i++) {
		*(volatile u32 *)(more + i * SLOT_SIZE) = free_slot;
		free_slot = more + i * SLOT_SIZE;
	}
	irq_restore(st);
	return 0;
}
/* The word the game has at a, also if it is one of the two that hooks replaced. */
static u32 original_word(u32 a)
{
	Desc *d;
	u32 i, k, w = 0, turns = 0;                              /* limited: the same function may be hooked in twice */
	for (k = 0; k < 2; k++) {
		u32 jump = *(volatile u32 *)(a - 4 * k);
		bool found = false;
		for (i = 0; (d = hook_at(i)); i++)               /* stacked hooks: each knows what was there before it */
			if (d->live && d->addr == a - 4 * k && jump_of(d) == jump && turns++ < 256) { jump = d->orig[0]; w = d->orig[k]; found = true; i = ~0u; }
		if (found) return w;
	}
	return *(volatile u32 *)a;
}
static u32 look_for(u32 from, u32 to, const void *pattern, u32 count)
{
	const u32 *p = (const u32 *)pattern;
	u32 i, k, at, end, best = 0;
	Desc *d;
	if (!count || (from & 3) || to <= from || !ee_ok(from, to - from) || to - from < count * 4) return 0;
	end = to - count * 4;
	for (at = from; at <= end; at += 4) {
		for (i = 0; i < count && !((((volatile u32 *)at)[i] ^ p[2 * i]) & p[2 * i + 1]); i++) ;
		if (i == count) { best = at; break; }
	}
	/* Another plugin's hook may sit in what we look for: try around each of them as if it weren't there. */
	for (k = 0; (d = hook_at(k)); k++) {
		if (!d->live || d->addr + 4 < from || d->addr >= to) continue;
		for (at = d->addr - (count - 1) * 4; at != d->addr + 8; at += 4) {
			if (at < from || at > end || (best && at >= best)) continue;
			for (i = 0; i < count && !((original_word(at + 4 * i) ^ p[2 * i]) & p[2 * i + 1]); i++) ;
			if (i == count) best = at;
		}
	}
	return best;
}
static u32 do_find(u32 from, u32 to, u32 list, u32 count)
{
	static u32 p[2 * MAX_PATTERN];
	if (count > MAX_PATTERN) return 0;
	iop_copy(list, (u32)p, count * 8, 0);
	return look_for(from, to, p, count);
}

/* ---- plugins that live in main RAM ------------------------------------- */
static void put_char(char c)
{
	while (*(volatile u32 *)0x1000F130 & 0x8000) ;       /* the serial port, PCSX2 shows it in its log */
	*(volatile u8 *)0x1000F180 = c;
}
static void ram_print(const char *f, const u32 *v, u32 n)
{
	u32 used = 0;
	for (; *f; f++) {
		if (*f != '%') { put_char(*f); continue; }
		char pad = ' ', digits[12];
		int width = 0, k = 0;
		if (*++f == '0') { pad = '0'; f++; }
		for (; *f >= '0' && *f <= '9'; f++) width = width * 10 + *f - '0';
		if (!*f) return;
		if (*f == '%') { put_char('%'); continue; }
		u32 x = used < n ? v[used] : 0;
		used++;
		if (*f == 'c') { put_char(x); continue; }
		if (*f == 's') { for (const char *t = x ? (const char *)x : "(null)"; *t; t++) put_char(*t); continue; }
		const u32 base = *f == 'x' ? 16 : 10;
		const bool minus = *f == 'd' && (s32)x < 0;
		if (minus) { x = -x; put_char('-'); width--; }
		do digits[k++] = "0123456789abcdef"[x % base]; while (x /= base);
		for (; width > k; width--) put_char(pad);
		while (k) put_char(digits[--k]);
	}
}
static void ram_write_code(u32 to, const void *from, u32 bytes)
{
	for (u32 i = 0; i < bytes; i++) ((volatile u8 *)to)[i] = ((const u8 *)from)[i];
	flush_code();
}
/* The IOP finds the request by its address and fetches or stores the data itself. */
static void ram_file(FileRequest *r)
{
	static u32 posted;
	r->state = FILE_BUSY;
	u32 st = irq_off();
	const int problem = dead || !link_up() ? ERR_LINK : posted - iop_rd(MB(file_done)) >= FILE_REQUESTS ? ERR_FULL : 0;
	if (!problem) {
		iop_wr(MB(file) + posted % FILE_REQUESTS * 4, ptr(r));
		iop_wr(MB(file_posted), ++posted);
	}
	irq_restore(st);
	if (problem) { r->result = problem; r->state = FILE_DONE; }
}
/* ---- addresses with a name, so that plugins find each other --------------- */
struct Published { const char *name; u32 at; };               /* there is no room for the names here, they stay with the plugin */
static Published names[MAX_PUBLISHED];
static int n_names;                                          /* entries never go away, so looking needs no lock */
static u32 published(const char *name)
{
	for (int i = 0; i < n_names; i++)
		for (int k = 0; names[i].name[k] == name[k]; k++) if (!name[k]) return names[i].at;
	return 0;
}
static int publish(const char *name, u32 at)
{
	int length = 0, r = 0;
	while (length < PUBLISHED_NAME && name[length]) length++;
	if (!length || length == PUBLISHED_NAME || !at) return ERR_ARG;
	const u32 st = irq_off();
	if (u32 before = published(name)) r = before == at ? 0 : ERR_BUSY;
	else if (n_names == MAX_PUBLISHED) r = ERR_FULL;
	else {
		names[n_names] = { name, at };
		asm volatile("" ::: "memory");
		n_names++;
	}
	irq_restore(st);
	return r;
}
static const RamApi ram_api{ ram_print, look_for, ram_write_code, ram_file, publish, published };
static RamInfo *ram_frames;

static void do_relocate(u32 image, u32 list, u32 count)
{
	RamRelocation r;
	for (; count; count--, list += sizeof(r)) {
		iop_copy(list, (u32)&r, sizeof(r), 0);
		volatile u32 *w = (volatile u32 *)(image + (r.where & ~3u));
		const u32 t = image + r.target;
		switch (r.where & 3) {
		case RAM_WORD: *w = t; break;
		case RAM_JUMP: *w = (*w & 0xFC000000) | (t >> 2 & 0x03FFFFFF); break;
		case RAM_HIGH: *w = (*w & 0xFFFF0000) | ((t + 0x8000) >> 16); break;
		case RAM_LOW:  *w = (*w & 0xFFFF0000) | (t & 0xFFFF); break;
		}
	}
}
static int do_place(const u32 *p)
{
	for (const u32 *q = p; q && q[0]; q += 2 + q[1] / 4) if (!ee_ok(q[0], q[1])) return ERR_FAULT;
	for (; p && p[0]; p += 2 + p[1] / 4)
		for (u32 i = 0; i < p[1] / 4; i++) ((volatile u32 *)p[0])[i] = p[2 + i];
	flush_code();
	return 0;
}
static int do_attach(RamInfo *i)
{
	RamInfo **last = &ram_frames;
	i->api = &ram_api;
	i->next = nullptr;
	if (!i->frame) return 0;
	while (*last) last = &(*last)->next;
	*last = i;
	return 0;
}

static void do_request(int c, u32 stack)
{
	u32 a[26], r[3] = { 0, 0, 0 }, i, op = iop_rd(CH(c, op));
	iop_copy(CH(c, a), (u32)a, sizeof(a), 0);
	switch (op) {
	case OP_READ:
		if (!ee_ok(a[0], a[2])) { r[0] = ERR_FAULT; break; }
		iop_copy(a[1], a[0], a[2], 1);
		break;
	case OP_WRITE:
		if (!ee_ok(a[0], a[2])) { r[0] = ERR_FAULT; break; }
		iop_copy(a[1], a[0], a[2], 0);
		if (a[3]) flush_code();
		break;
	case OP_FILL:
		if (!ee_ok(a[0], a[2])) { r[0] = ERR_FAULT; break; }
		for (i = 0; i < a[2]; i++) ((volatile u8 *)a[0])[i] = a[1];
		break;
	case OP_READSTR:
		if (!a[2]) { r[0] = ERR_ARG; break; }
		for (i = 0; i + 1 < a[2]; i++) {
			if (!ee_ok(a[0] + i, 1)) { if (!i) r[0] = ERR_FAULT; break; }
			if (!*(volatile u8 *)(a[0] + i)) break;
		}
		if (r[0]) break;
		iop_copy(a[1], a[0], i, 1);
		{ static const u8 nul = 0; iop_copy(a[1] + i, (u32)&nul, 1, 1); }
		r[0] = i;
		break;
	case OP_CALL:
		if ((a[0] & 3) || !ee_ok(a[0], 4)) { a[25] = 1; break; }
		a[25] = 0;
		call_registers(a, r, stack);
		break;
	case OP_HOOK:
		r[0] = do_hook(a[0], a[1], a[2], a[3], a[4]);
		break;
	case OP_FIND:
		r[0] = do_find(a[0], a[1], a[2], a[3]);
		break;
	case OP_RELOCATE:
		do_relocate(a[0], a[1], a[2]);
		break;
	case OP_PLACE:
		r[0] = do_place((const u32 *)a[0]);
		break;
	case OP_PUBLISH:
		r[0] = publish((const char *)a[0], a[1]);
		break;
	case OP_PUBLISHED: {
		char name[PUBLISHED_NAME];
		iop_copy(a[0], (u32)name, sizeof(name), 0);
		r[0] = published(name);
		break;
	}
	case OP_ATTACH:
		r[0] = do_attach((RamInfo *)a[0]);
		break;
	case OP_FORGET:
		do_forget(a[0], a[1]);
		break;
	case OP_GONE:
		r[0] = do_gone(a[0]);
		break;
	case OP_GROW:
		r[0] = do_grow(a[0], a[1]);
		break;
	case OP_UNHOOK:
		r[0] = do_unhook(a[0]);
		break;
	default:
		r[0] = ERR_ARG;
	}
	if (op == OP_CALL) iop_wr(CH(c, a[25]), a[25]);
	iop_copy(CH(c, r), (u32)r, sizeof(r), 1);
}

/* stack: where irxme_call() runs functions, 0 = here */
static int poll_request(int c, u32 *ack, u32 stack)
{
	u32 s = iop_rd(CH(c, rq_seq));
	if (s == *ack || !link_up()) return 0;
	do_request(c, stack);
	*ack = s;
	iop_wr(CH(c, rq_ack), s);
	return 1;
}

/* ---- events: hand control to an IOP callback --------------------------- */
static void event(Frame *f, u32 kind, u32 hook)
{
	u32 st, regs[64], c, i, seq, ack, last;
	if (!link_up()) return;

	st = irq_off();
	for (c = 1; c < CHANNELS && (chan_busy >> c) & 1; c++) ;
	if (c < CHANNELS) chan_busy |= 1u << c;
	irq_restore(st);
	if (c == CHANNELS) { iop_wr(MB(dropped), iop_rd(MB(dropped)) + 1); return; }

	if (f) {
		for (i = 0; i < 32; i++) { regs[i] = f->gpr[i].lo; regs[32 + i] = f->fpr[i]; }
		regs[0] = 0;
		iop_copy(CH(c, gpr), (u32)regs, sizeof(regs), 1);
		iop_wr(CH(c, cookie), f->cookie);
		iop_wr(CH(c, scratch), f->used);
	}
	iop_wr(CH(c, skip), 0);
	iop_wr(CH(c, ev_kind), kind);
	iop_wr(CH(c, ev_hook), hook);
	iop_wr(CH(c, ev_frame), (u32)f);
	ack = iop_rd(CH(c, rq_ack));
	seq = ++seqs[c];
	iop_wr(CH(c, ev_seq), seq);

	last = clock();
	while (iop_rd(CH(c, ev_done)) != seq) {
		if (poll_request(c, &ack, f ? (u32)f->gpr[29].lo : 0)) last = clock();
		else if (dead) return;                 /* channel stays claimed */
		else if (clock() - last > 10u * HZ) { give_up(); return; }
	}

	if (f) {
		u32 now[64];
		iop_copy(CH(c, gpr), (u32)now, sizeof(now), 0);
		for (i = 1; i < 32; i++) {
			if (i == 29 || now[i] == regs[i]) continue; /* keep untouched 64/128-bit values */
			f->gpr[i].lo = (u64)(s64)(s32)now[i];
		}
		for (i = 0; i < 32; i++) f->fpr[i] = now[32 + i];
		f->cookie = iop_rd(CH(c, cookie));
		f->used = iop_rd(CH(c, scratch));
		if (kind == EV_PRE) f->skip = iop_rd(CH(c, skip));
	}
	st = irq_off();
	chan_busy &= ~(1u << c);
	irq_restore(st);
}

extern "C" void hook_dispatch(Frame *f)
{
	Desc *d = (Desc *)f->desc;
	if (d->flags & HOOK_PRE) event(f, EV_PRE, d->id);
	if (d->flags & HOOK_MID) return;
	if (!f->skip) call_frame(f, (u32)d->tramp);
	if (d->flags & HOOK_POST) event(f, EV_POST, d->id);
}

/* ---- agent thread ------------------------------------------------------ */
/* Waking the agent makes the kernel save the interrupted thread's registers below its $sp. Some games keep other data in $sp
 * while they draw (Ratchet & Clank), and are still drawing when a frame took too long: their registers would be lost.
 * So the agent has to wait for the next frame then. */
static u32 saved_sp;                         /* where the kernel keeps $sp of what an interrupt stopped, 0 = unknown */
static bool own_stacks;                      /* this game has stacks that the kernel doesn't know */
static u32 held;
static void find_saved_sp()
{
	/* The kernel's code for interrupts begins with lui $k0, 0x8000 and sq $sp, x($k0). x may differ between consoles. */
	const u32 st = kmode_on(), *code = (const u32 *)0x80000200;
	const u32 first = code[0], second = code[1];
	kmode_off(st);
	if (first == 0x3C1A8000 && second >> 16 == 0x7F5D && !(second & 0x800F)) saved_sp = 0x80000000 + (second & 0xffff);
}
static bool may_switch()
{
	struct { int status; u32 function, stack, size, more[12]; } t;
	if (!saved_sp) return true;
	const u32 st = kmode_on(), sp = *(volatile u32 *)saved_sp;   /* interrupt handlers run in user mode: a console crashes without this */
	kmode_off(st);
	if (sp - 0x80000000 < 0x80000) return true;                  /* the kernel itself */
	const int id = kernel(iGetThreadId);
	if (id <= 0 || kernel(iReferThreadStatus, id, ptr(&t)) < 0 || sp - t.stack <= t.size) return true;
	for (const Part *p = &first_part; p; p = p->next)            /* in a hook */
		if (sp >= ptr(p->slots) && sp <= ptr(p->end)) return true;
	if ((sp & 15) || !ee_ok(sp, 0) || sp >= 0x02000000) { held = 0; return false; }
	if (++held >= 30) own_stacks = true;                         /* half a second: this is a stack */
	return own_stacks;
}
static int on_vblank(int)
{
	if (may_switch()) { held = 0; kernel(iSignalSema, vsema); }
	asm volatile("sync.l\n ei");
	return 0;
}
static void agent(void *)
{
	u32 n = 0, last, missed = 0;
	for (;;) {
		kernel(WaitSema, vsema);
		for (RamInfo *i = ram_frames; i; i = i->next) i->frame();   /* these need no IOP */
		if (!link_up()) continue;
		iop_wr(MB(vblank), ++n);
		if (slot_misses != missed) iop_wr(MB(missed), missed = slot_misses);
		if (iop_rd(MB(frame_on))) event(0, EV_FRAME, 0);
		if (!poll_request(0, &ch0_ack, 0)) continue;
		/* stay a moment for follow-up requests from the same IOP thread */
		for (last = clock(); clock() - last < HZ / 2500; )
			if (poll_request(0, &ch0_ack, 0)) last = clock();
	}
}

/* Runs on the game thread that hit the loader's trigger. */
extern "C" void agent_entry()
{
	struct { int status; void (*func)(void *); void *stack; int size; u32 gp; int prio, cur; u32 attr, opt; } t;
	struct { int count, max, init, wait; u32 attr, opt; } s;
	u32 *p, last;
	int tid;
	for (p = __bss_start; p < __bss_end; p++) *p = 0;
	for (tid = 0; tid < FIRST_SLOTS; tid++) {
		*(u32 *)slots[tid] = free_slot;
		free_slot = (u32)slots[tid];
	}

	/* Serve the IOP until every plugin has been loaded, so all hooks are
	 * in place before the game takes another step. */
	if (!link_up()) return;
	iop_wr(MB(alive), 1);
	last = clock();
	while (!iop_rd(MB(boot_done))) {
		if (poll_request(0, &ch0_ack, 0)) last = clock();
		else if (!link_up()) return;
		else if (clock() - last > 12u * HZ) { give_up(); return; }
	}

	s.count = 0; s.max = 1; s.init = 0; s.wait = 0; s.attr = s.opt = 0;
	vsema = kernel(CreateSema, ptr(&s));
	t.status = 0; t.func = agent; t.stack = agent_stack; t.size = sizeof(agent_stack);
	register u32 gp asm("$28");
	asm("" : "=r"(gp));
	t.gp = gp; t.prio = 0; t.cur = 0; t.attr = t.opt = 0;
	tid = kernel(CreateThread, ptr(&t));
	if (vsema < 0 || tid < 0) return;
	find_saved_sp();
	kernel(StartThread, tid);
	kernel(AddIntcHandler, 2, ptr(on_vblank)); /* INTC_VBLANK_S */
	kernel(EnableIntc, 2);
}

// ---- the parts that C++ can't express --------------------------------------
// Taking a slot, saving and restoring all registers, and calling a function
// with a given register set.
#define FIELD(name) [name] "i"(__builtin_offsetof(Frame, name))
asm(R"(
	.text
	.set push
	.set noreorder
	.set noat

/* Previous Status goes to $4; clobbers $2. */
	.macro IRQ_OFF
	mfc0  $4, $12
91:	di
	sync.p
	mfc0  $2, $12
	srl   $2, $2, 16
	andi  $2, $2, 1
	bnez  $2, 91b
	 nop
	.endm
	.macro IRQ_RESTORE
	srl   $2, $4, 16
	andi  $2, $2, 1
	beqz  $2, 92f
	 nop
	ei
92:
	.endm

/* Reached from a generated hook stub:
 *   sp already lowered by %[entry], original $at at 0(sp), $at = descriptor.
 *
 * Game threads can have small stacks and several hooks may sit on one
 * function, so nothing of ours stays on the game's stack: we take a slot,
 * save the complete user register set there and run on the slot's own stack.
 * The same path serves function hooks and mid-function hooks. */
	.globl hook_common
hook_common:
	sq    $2, 16($sp)
	sq    $3, 32($sp)
	sq    $4, 48($sp)
	IRQ_OFF
	lui   $2, %%hi(free_slot)
	lw    $3, %%lo(free_slot)($2)
	beqz  $3, 1f
	 nop
	lw    $2, 0($3)
	sq    $5, 64($sp)
	lui   $5, %%hi(free_slot)
	sw    $2, %%lo(free_slot)($5)
	lq    $5, 64($sp)
1:	IRQ_RESTORE
	bnez  $3, 2f
	 nop
	/* every slot in use: run the original as if not hooked */
	lui   $3, %%hi(slot_misses)
	lw    $2, %%lo(slot_misses)($3)
	addiu $2, $2, 1
	sw    $2, %%lo(slot_misses)($3)
	lq    $2, 16($sp)
	lq    $3, 32($sp)
	lq    $4, 48($sp)
	lw    $1, %[pass]($1)
	jr    $1
	 nop

2:	addiu $3, $3, %[stack]        /* $3 = frame */
	.irp r,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	sq    $\r, (\r*16)($3)
	.endr
	lq    $2, 0($sp)
	sq    $2, (1*16)($3)
	lq    $2, 16($sp)
	sq    $2, (2*16)($3)
	lq    $2, 32($sp)
	sq    $2, (3*16)($3)
	lq    $2, 48($sp)
	sq    $2, (4*16)($3)
	sw    $1, %[desc]($3)
	addiu $2, $sp, %[entry]
	sd    $2, (29*16)($3)
	move  $sp, $3
	mflo  $2
	mfhi  $3
	sd    $2, %[hilo]($sp)
	sd    $3, %[hilo]+8($sp)
	mflo1 $2
	mfhi1 $3
	sd    $2, %[hilo]+16($sp)
	sd    $3, %[hilo]+24($sp)
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	swc1  $f\r, (%[fpr]+\r*4)($sp)
	.endr
	cfc1  $2, $31
	sw    $2, %[fcr31]($sp)
	sw    $0, %[skip]($sp)
	sw    $0, %[cookie]($sp)
	sw    $0, %[used]($sp)
	jal   hook_dispatch
	 move $4, $sp

	lw    $2, %[fcr31]($sp)
	ctc1  $2, $31
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	lwc1  $f\r, (%[fpr]+\r*4)($sp)
	.endr
	ld    $2, %[hilo]($sp)
	ld    $3, %[hilo]+8($sp)
	mtlo  $2
	mthi  $3
	ld    $2, %[hilo]+16($sp)
	ld    $3, %[hilo]+24($sp)
	mtlo1 $2
	mthi1 $3
	.irp r,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	lq    $\r, (\r*16)($sp)
	.endr
	/* back to the game's stack, then give the slot back */
	move  $3, $sp
	lw    $2, (29*16)($3)
	addiu $sp, $2, -%[entry]
	lq    $2, (1*16)($3)
	sq    $2, 0($sp)
	lq    $2, (2*16)($3)
	sq    $2, 16($sp)
	lq    $2, (3*16)($3)
	sq    $2, 32($sp)
	lq    $2, (4*16)($3)
	sq    $2, 48($sp)
	lw    $1, %[desc]($3)
	lw    $1, %[tail]($1)
	addiu $3, $3, -%[stack]
	IRQ_OFF
	sq    $5, 64($sp)
	lui   $5, %%hi(free_slot)
	lw    $2, %%lo(free_slot)($5)
	sw    $2, 0($3)
	sw    $3, %%lo(free_slot)($5)
	lq    $5, 64($sp)
	IRQ_RESTORE
	lq    $2, 16($sp)
	lq    $3, 32($sp)
	lq    $4, 48($sp)
	jr    $1                        /* tail restores $at and sp */
	 nop

/* Reached from the stub of a native hook: sp already lowered by %[native_room], original $at at 72(sp), $at = descriptor.
 *
 * Compiled code may change registers that the original leaves alone, and code patched in by another mod may count on
 * those. So all but the results are kept: $1, $4 to $15, $24, $25 (their lower 64 bits), $f1 to $f19. Up to eight
 * arguments on the stack are carried over. */
	.globl native_common
native_common:
	sd    $31, 64($sp)
	.irp r,4,5,6,7,8,9,10,11,12,13,14,15
	sd    $\r, (80+(\r-4)*8)($sp)
	.endr
	sd    $24, 176($sp)
	sd    $25, 184($sp)
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19
	swc1  $f\r, (188+\r*4)($sp)
	.endr
	.irp n,0,1,2,3,4,5,6,7
	ld    $15, (%[native_room]+\n*8)($sp)
	sd    $15, (\n*8)($sp)
	.endr
	ld    $15, 168($sp)
	lw    $1, %[native]($1)
	jalr  $1
	 nop
	.irp r,4,5,6,7,8,9,10,11,12,13,14,15
	ld    $\r, (80+(\r-4)*8)($sp)
	.endr
	ld    $24, 176($sp)
	ld    $25, 184($sp)
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19
	lwc1  $f\r, (188+\r*4)($sp)
	.endr
	ld    $1, 72($sp)
	ld    $31, 64($sp)
	jr    $31
	 addiu $sp, $sp, %[native_room]

/* void call_frame(Frame *f, u32 func)
 * Runs func with the frame's argument registers on the game's own stack, at
 * the caller's sp: stack arguments are in place and func has exactly the
 * room it would have without the hook. Results go back into the frame. */
	.globl call_frame
call_frame:
	addiu $sp, $sp, -16
	sd    $31, 0($sp)
	sd    $16, 8($sp)
	move  $16, $4
	move  $25, $5
	sw    $sp, %[savesp]($16)
	.irp r,2,3,4,5,6,7,8,9,10,11,12,13,14,15,24
	lq    $\r, (\r*16)($16)
	.endr
	.irp r,12,13,14,15,16,17,18,19
	lwc1  $f\r, (%[fpr]+\r*4)($16)
	.endr
	lw    $sp, (29*16)($16)
	jalr  $25
	 nop
	sq    $2, (2*16)($16)
	sq    $3, (3*16)($16)
	swc1  $f0, %[fpr]($16)
	swc1  $f1, (%[fpr]+4)($16)
	lw    $sp, %[savesp]($16)
	ld    $31, 0($sp)
	ld    $16, 8($sp)
	jr    $31
	 addiu $sp, $sp, 16

/* void call_registers(const u32 *in, u32 *out, u32 stack)
 * in: func, 8 ints, 8 floats, 8 stack words. out: v0, v1, f0.
 * stack: run func there, or 0 to stay on the current stack. */
	.globl call_registers
call_registers:
	addiu $sp, $sp, -32
	sd    $31, 0($sp)
	sd    $16, 8($sp)
	sd    $17, 16($sp)
	move  $16, $5
	move  $17, $sp
	bnez  $6, 1f
	 move $2, $4
	move  $6, $sp
1:	addiu $6, $6, -64
	li    $3, -16
	and   $sp, $6, $3
	.irp n,0,1,2,3,4,5,6,7
	lw    $3, ((17+\n)*4)($2)
	sd    $3, (\n*8)($sp)
	.endr
	lwc1  $f12, (9*4)($2)
	lwc1  $f13, (10*4)($2)
	lwc1  $f14, (11*4)($2)
	lwc1  $f15, (12*4)($2)
	lwc1  $f16, (13*4)($2)
	lwc1  $f17, (14*4)($2)
	lwc1  $f18, (15*4)($2)
	lwc1  $f19, (16*4)($2)
	lw    $25, 0($2)
	.irp n,4,5,6,7,8,9,10,11
	lw    $\n, ((\n-3)*4)($2)
	.endr
	jalr  $25
	 nop
	sw    $2, 0($16)
	sw    $3, 4($16)
	swc1  $f0, 8($16)
	move  $sp, $17
	ld    $31, 0($sp)
	ld    $16, 8($sp)
	ld    $17, 16($sp)
	jr    $31
	 addiu $sp, $sp, 32
	.set pop
)" :: FIELD(hilo), FIELD(fpr), FIELD(fcr31), FIELD(desc), FIELD(skip), FIELD(cookie), FIELD(used), FIELD(savesp),
	[tail] "i"(__builtin_offsetof(Desc, tail)), [pass] "i"(__builtin_offsetof(Desc, pass)),
	[native] "i"(__builtin_offsetof(Desc, native)), [native_room] "i"(NATIVE), [stack] "i"(SLOT_STACK), [entry] "i"(ENTRY));
