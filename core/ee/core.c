/*
 * EE agent. Lives in the 1 MiB window the pnach reserved, is uploaded by
 * irxme.irx, and does on behalf of the IOP what only the EE can do: touch
 * game memory, call game functions, and catch hooked calls.
 *
 * All communication goes through a mailbox in IOP RAM, which the EE can
 * address directly. No SIF RPC/CMD is used, so nothing the game registered
 * there is disturbed. Built with -G0 and never touches $gp, so game code
 * called from here always sees the game's own $gp.
 */
#include <irxme_shared.h>
#include "frame.h"
typedef unsigned int u32; typedef unsigned char u8; typedef int s32;
typedef unsigned long long u64; typedef long long s64;

typedef struct { u64 lo, hi; } q128;
typedef struct Frame {
	q128 gpr[32];
	u64 hilo[4];
	u32 fpr[32];
	u32 fcr31, desc, skip, cookie, used, savesp, pad[2];
	u8 scratch[IRXME_FRAME_SCRATCH];
} Frame;
_Static_assert(__builtin_offsetof(Frame, hilo) == FR_HILO, "");
_Static_assert(__builtin_offsetof(Frame, fpr) == FR_FPR, "");
_Static_assert(__builtin_offsetof(Frame, desc) == FR_DESC, "");
_Static_assert(__builtin_offsetof(Frame, used) == FR_USED, "");
_Static_assert(__builtin_offsetof(Frame, savesp) == FR_SAVESP, "");
_Static_assert(SLOT_STACK + FR_SIZE == SLOT_SIZE, "");
_Static_assert(__builtin_offsetof(Frame, scratch) == FR_SCRATCH, "");
_Static_assert(sizeof(Frame) == FR_SIZE, "");
_Static_assert(IRXME_FRAME_SCRATCH_OFF == FR_SCRATCH, "");

typedef struct Desc {
	u32 tail;               /* must stay first: DESC_TAIL */
	u32 pass;               /* DESC_PASS: straight to the original */
	u32 addr, flags, id, live, orig[2];
	u32 stub[8];            /* what the game jumps to       */
	u32 tramp[4];           /* moved instructions + return  */
	u32 tailcode[4], passcode[4];
} Desc;

extern void irxme_hook_common(void);
extern void irxme_call_frame(Frame *f, u32 func);
extern void irxme_call_regs(const u32 *in, u32 *out, u32 stack);
extern int k_AddIntcHandler(int cause, int (*h)(int), int next);
extern int k_EnableIntc(int cause);
extern int k_CreateThread(void *t);
extern int k_StartThread(int id, void *arg);
extern int k_CreateSema(void *s);
extern int k_iSignalSema(int id);
extern int k_WaitSema(int id);
extern void k_FlushCache(int op);
extern u32 irxme_get_gp(void);
extern u32 __bss_start[], __bss_end[];

void core_entry(void);
/* mbox_iop is filled in by the IRX before it uploads this image. */
__attribute__((section(".irxmehdr"), used))
volatile IrxmeCoreHdr irxme_hdr = { IRXME_MAGIC, (u32)core_entry, 0, IRXME_PROTO_VER };

static Desc descs[IRXME_MAX_HOOKS] __attribute__((aligned(64)));
static u8 slots[N_SLOTS][SLOT_SIZE] __attribute__((aligned(16)));
u32 irxme_free_slot, irxme_slot_misses;   /* used from asm.S */
static u32 chan_busy, seqs[IRXME_CHANS], ch0_ack;
static volatile u32 dead;
static int vsema;
static u8 agent_stack[0x4000] __attribute__((aligned(16)));

#define HZ       294912000u
#define COUNT()  ({ u32 c_; __asm__ volatile("mfc0 %0, $9" : "=r"(c_)); c_; })

/* ---- interrupts and kernel mode --------------------------------------- */
static inline u32 irq_off(void)
{
	u32 st, t;
	__asm__ volatile(".set push\n.set noreorder\n"
		"mfc0 %0, $12\n"
		"1: di\n sync.p\n mfc0 %1, $12\n srl %1, %1, 16\n andi %1, %1, 1\n"
		"bnez %1, 1b\n nop\n.set pop" : "=&r"(st), "=&r"(t) :: "memory");
	return st;
}
static inline void irq_restore(u32 st)
{
	if (st & 0x10000) __asm__ volatile("ei" ::: "memory");
}
static inline u32 kmode_on(void)
{
	u32 st = irq_off();
	/* clear KSU -> kernel mode; EIE stays off */
	__asm__ volatile("mtc0 %0, $12\n sync.p" :: "r"(st & ~0x10018u) : "memory");
	return st;
}
static inline void kmode_off(u32 st)
{
	__asm__ volatile("sync.l\n mtc0 %0, $12\n sync.p" :: "r"(st & ~0x10000u) : "memory");
	irq_restore(st);
}

#define IOPRAM(a) ((a) + 0xBC000000u)
static u32 iop_rd(u32 a)
{
	u32 st = kmode_on(), v = *(volatile u32 *)IOPRAM(a);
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
	volatile u32 *p = (volatile u32 *)IOPRAM(a);
	u32 ok;
	do {
		u32 st = kmode_on();
		*p = v;
		__asm__ volatile("sync.l");
		ok = *p == v;
		kmode_off(st);
	} while (!ok);
}
/* Copies in pieces so interrupts are never held off for long. */
static void iop_copy(u32 iop, u32 ee, u32 len, int to_iop)
{
	while (len) {
		u32 n = len > 256 ? 256 : len, i = 0, bad = 0, st = kmode_on();
		volatile u8 *p = (volatile u8 *)IOPRAM(iop), *e = (volatile u8 *)ee;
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

#define MB(field)    (irxme_hdr.mbox_iop + __builtin_offsetof(IrxmeMbox, field))
#define CH(c, field) (MB(ch) + (c) * sizeof(IrxmeChan) + __builtin_offsetof(IrxmeChan, field))

static int link_up(void)
{
	if (dead) return 0;
	if (iop_rd(MB(magic)) == IRXME_MAGIC) return 1;
	dead = 1; /* the IOP was rebooted under us: run the game unmodified */
	return 0;
}
static void give_up(void)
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
static void flush_code(void) { k_FlushCache(0); k_FlushCache(2); }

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
#define J(a)   (0x08000000u | (((u32)(a) >> 2) & 0x03ffffff))

static int do_hook(u32 id, u32 addr, u32 flags, u32 native, u32 slot)
{
	Desc *d;
	u32 *t = (u32 *)addr, st, n = 0;
	int k0, k1;
	if (id >= IRXME_MAX_HOOKS || (addr & 3) || !ee_ok(addr, 8) || addr >= 0x02000000) return IRXME_ERR_ARG;
	if ((flags & IRXME_HOOK_NATIVE) && (!ee_ok(native, 4) || (slot & 3) || (slot && !ee_ok(slot, 4)))) return IRXME_ERR_ARG;
	d = &descs[id];
	k0 = insn_kind(t[0]); k1 = insn_kind(t[1]);
	/* A jump in the first slot is fine for functions (that is what an
	 * already hooked function looks like), since its delay slot moves too. */
	if (k0 == 2 || k1 || (k0 && (flags & IRXME_HOOK_MID))) return IRXME_ERR_RELOC;
	d->addr = addr; d->flags = flags; d->id = id;
	d->orig[0] = d->tramp[0] = t[0];
	d->orig[1] = d->tramp[1] = t[1];
	d->tramp[2] = J(addr + 8);
	d->tramp[3] = 0;
	if (flags & IRXME_HOOK_NATIVE) {
		d->stub[0] = J(native);
	} else {
		d->stub[0] = 0x27BD0000 | (-ENTRY & 0xffff);     /* addiu sp, sp, -ENTRY */
		d->stub[1] = 0x7FA10000;                         /* sq    at, 0(sp)        */
		d->stub[2] = 0x3C010000 | ((u32)d >> 16);        /* lui   at, hi(d)        */
		d->stub[3] = J(irxme_hook_common);
		d->stub[4] = 0x34210000 | ((u32)d & 0xffff);     /* ori   at, at, lo(d)    */
		d->tail = (u32)d->tailcode;
		d->pass = (u32)d->passcode;
		d->passcode[0] = 0x7BA10000;                     /* lq    at, 0(sp)        */
		d->passcode[1] = J(d->tramp);
		d->passcode[2] = 0x27BD0000 | ENTRY;
		d->tailcode[n++] = 0x7BA10000;
		if (flags & IRXME_HOOK_MID) {
			d->tailcode[n++] = J(d->tramp);
			d->tailcode[n++] = 0x27BD0000 | ENTRY;
		} else {
			d->tailcode[n++] = 0x03E00008;               /* jr    ra               */
			d->tailcode[n++] = 0x27BD0000 | ENTRY;
		}
	}
	d->live = 1;
	if ((flags & IRXME_HOOK_NATIVE) && slot) *(volatile u32 *)slot = (u32)d->tramp; /* before going live */
	flush_code();
	st = irq_off();
	t[1] = 0;
	t[0] = (flags & IRXME_HOOK_NATIVE) ? d->stub[0] : J(d->stub);
	irq_restore(st);
	flush_code();
	return 0;
}
static int do_unhook(u32 id)
{
	Desc *d;
	u32 *t, st, want;
	if (id >= IRXME_MAX_HOOKS || !descs[id].live) return IRXME_ERR_ARG;
	d = &descs[id];
	t = (u32 *)d->addr;
	want = (d->flags & IRXME_HOOK_NATIVE) ? d->stub[0] : J(d->stub);
	if (t[0] != want) {
		/* Another hook sits on top and still jumps here. Keep the code,
		 * drop the callbacks. */
		d->flags &= ~(IRXME_HOOK_PRE | IRXME_HOOK_POST);
		return IRXME_ERR_BUSY;
	}
	st = irq_off();
	t[0] = d->orig[0];
	t[1] = d->orig[1];
	irq_restore(st);
	flush_code();
	d->live = 0;
	d->flags &= ~(IRXME_HOOK_PRE | IRXME_HOOK_POST);
	return 0;
}

static void do_request(int c, u32 stack)
{
	u32 a[26], r[3] = { 0, 0, 0 }, i, op = iop_rd(CH(c, op));
	iop_copy(CH(c, a), (u32)a, sizeof(a), 0);
	switch (op) {
	case IRXME_OP_READ:
		if (!ee_ok(a[0], a[2])) { r[0] = IRXME_ERR_FAULT; break; }
		iop_copy(a[1], a[0], a[2], 1);
		break;
	case IRXME_OP_WRITE:
		if (!ee_ok(a[0], a[2])) { r[0] = IRXME_ERR_FAULT; break; }
		iop_copy(a[1], a[0], a[2], 0);
		if (a[3]) flush_code();
		break;
	case IRXME_OP_FILL:
		if (!ee_ok(a[0], a[2])) { r[0] = IRXME_ERR_FAULT; break; }
		for (i = 0; i < a[2]; i++) ((volatile u8 *)a[0])[i] = a[1];
		break;
	case IRXME_OP_READSTR:
		if (!a[2]) { r[0] = IRXME_ERR_ARG; break; }
		for (i = 0; i + 1 < a[2]; i++) {
			if (!ee_ok(a[0] + i, 1)) { if (!i) r[0] = IRXME_ERR_FAULT; break; }
			if (!*(volatile u8 *)(a[0] + i)) break;
		}
		if (r[0]) break;
		iop_copy(a[1], a[0], i, 1);
		{ static const u8 nul; iop_copy(a[1] + i, (u32)&nul, 1, 1); }
		r[0] = i;
		break;
	case IRXME_OP_CALL:
		if ((a[0] & 3) || !ee_ok(a[0], 4)) { a[25] = 1; break; }
		a[25] = 0;
		irxme_call_regs(a, r, stack);
		break;
	case IRXME_OP_HOOK:
		r[0] = do_hook(a[0], a[1], a[2], a[3], a[4]);
		break;
	case IRXME_OP_UNHOOK:
		r[0] = do_unhook(a[0]);
		break;
	default:
		r[0] = IRXME_ERR_ARG;
	}
	if (op == IRXME_OP_CALL) iop_wr(CH(c, a[25]), a[25]);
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
	for (c = 1; c < IRXME_CHANS && (chan_busy >> c) & 1; c++) ;
	if (c < IRXME_CHANS) chan_busy |= 1u << c;
	irq_restore(st);
	if (c == IRXME_CHANS) { iop_wr(MB(dropped), iop_rd(MB(dropped)) + 1); return; }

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

	last = COUNT();
	while (iop_rd(CH(c, ev_done)) != seq) {
		if (poll_request(c, &ack, f ? (u32)f->gpr[29].lo : 0)) last = COUNT();
		else if (dead) return;                 /* channel stays claimed */
		else if (COUNT() - last > 10u * HZ) { give_up(); return; }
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
		if (kind == IRXME_EV_PRE) f->skip = iop_rd(CH(c, skip));
	}
	st = irq_off();
	chan_busy &= ~(1u << c);
	irq_restore(st);
}

void irxme_hook_dispatch(Frame *f)
{
	Desc *d = (Desc *)f->desc;
	if (d->flags & IRXME_HOOK_PRE) event(f, IRXME_EV_PRE, d->id);
	if (d->flags & IRXME_HOOK_MID) return;
	if (!f->skip) irxme_call_frame(f, (u32)d->tramp);
	if (d->flags & IRXME_HOOK_POST) event(f, IRXME_EV_POST, d->id);
}

/* ---- agent thread ------------------------------------------------------ */
static int on_vblank(int cause)
{
	(void)cause;
	k_iSignalSema(vsema);
	__asm__ volatile("sync.l\n ei");
	return 0;
}
static void agent(void *arg)
{
	u32 n = 0, last;
	(void)arg;
	for (;;) {
		k_WaitSema(vsema);
		if (!link_up()) continue;
		iop_wr(MB(vblank), ++n);
		if (iop_rd(MB(frame_on))) event(0, IRXME_EV_FRAME, 0);
		if (!poll_request(0, &ch0_ack, 0)) continue;
		/* stay a moment for follow-up requests from the same IOP thread */
		for (last = COUNT(); COUNT() - last < HZ / 2500; )
			if (poll_request(0, &ch0_ack, 0)) last = COUNT();
	}
}

/* Runs on the game thread that hit the loader's trigger. */
void core_entry(void)
{
	struct { int status; void *func, *stack; int size; u32 gp; int prio, cur; u32 attr, opt; } t;
	struct { int count, max, init, wait; u32 attr, opt; } s;
	u32 *p, last;
	int tid;
	for (p = __bss_start; p < __bss_end; p++) *p = 0;
	for (tid = 0; tid < N_SLOTS; tid++) {
		*(u32 *)slots[tid] = irxme_free_slot;
		irxme_free_slot = (u32)slots[tid];
	}

	/* Serve the IOP until every plugin has been loaded, so all hooks are
	 * in place before the game takes another step. */
	if (!link_up()) return;
	iop_wr(MB(alive), 1);
	last = COUNT();
	while (!iop_rd(MB(boot_done))) {
		if (poll_request(0, &ch0_ack, 0)) last = COUNT();
		else if (!link_up()) return;
		else if (COUNT() - last > 12u * HZ) { give_up(); return; }
	}

	s.count = 0; s.max = 1; s.init = 0; s.wait = 0; s.attr = s.opt = 0;
	vsema = k_CreateSema(&s);
	t.status = 0; t.func = agent; t.stack = agent_stack; t.size = sizeof(agent_stack);
	t.gp = irxme_get_gp(); t.prio = 0; t.cur = 0; t.attr = t.opt = 0;
	tid = k_CreateThread(&t);
	if (vsema < 0 || tid < 0) return;
	k_StartThread(tid, 0);
	k_AddIntcHandler(2, on_vblank, 0); /* INTC_VBLANK_S */
	k_EnableIntc(2);
}
