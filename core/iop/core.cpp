// irxme.irx - uploads the EE agent, exports the irxme library, loads plugins.
#define IRXME_NO_TAG
#include <irxme.hpp>
extern "C" {
#include <thbase.h>
#include <thsemap.h>
#include <intrman.h>
#include <sifman.h>
#include <modload.h>
#include <ioman.h>
#include <sysclib.h>
}
using namespace irxme;

extern "C" irx_export_table irxme_exports;          // exports.cpp

alignas(64) static unsigned char agent[] = {
#embed "agent.bin"
};

IRX_ID("irxme", 1, 1);

#define ROOT "host:irxme/" IRXME_GAME_ID "/"
constexpr int PRIORITY = 40;
constexpr int POLL_US = 200;             // hook latency vs. IOP load
constexpr int MAX_FRAME = 8, MAX_BLOCKS = 96;

alignas(64) static Mailbox mbox;
static int worker_tid[CHANNELS], ch0_lock, api_lock;

static struct Hook { bool used; Callback *pre, *post; void *user; } hooks[MAX_HOOKS];
static struct { void (*cb)(void *); void *user; } frames[MAX_FRAME];
static struct Block { u32 addr, size; } blocks[MAX_BLOCKS]; /* sorted by address */
static int n_blocks;

/* ---- requests to the EE ------------------------------------------------ */
static int my_channel(void)
{
	int i, t = GetThreadId();
	for (i = 1; i < CHANNELS; i++)
		if (worker_tid[i] == t) return i;
	return 0;
}
static Channel *begin(void)
{
	int c = my_channel();
	if (!c) WaitSema(ch0_lock); /* any other thread shares the agent */
	return &mbox.ch[c];
}
static void end(Channel *c)
{
	if (c == &mbox.ch[0]) SignalSema(ch0_lock);
}
static int submit(Channel *c, u32 op)
{
	u32 seq = c->rq_seq + 1;
	int spin = 0;
	if (mbox.dead) return ERR_LINK;
	c->op = op;
	c->rq_seq = seq;
	while (c->rq_ack != seq) {
		if (mbox.dead) return ERR_LINK;
		if (++spin > 400) DelayThread(100);
	}
	return 0;
}
static int simple(u32 op, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4)
{
	Channel *c = begin();
	int r;
	c->a[0] = a0; c->a[1] = a1; c->a[2] = a2; c->a[3] = a3; c->a[4] = a4;
	r = submit(c, op);
	if (!r) r = c->r[0];
	end(c);
	return r;
}
static u32 physical(const void *p) { return reinterpret_cast<u32>(p) & 0x1fffff; }

int irxme::read(void *dst, u32 src, u32 len)  { return len ? simple(OP_READ, src, physical(dst), len, 0, 0) : 0; }
int irxme::write(u32 dst, const void *src, u32 len) { return len ? simple(OP_WRITE, dst, physical(src), len, 0, 0) : 0; }
int irxme::patch_code(u32 dst, const void *src, u32 len) { return len ? simple(OP_WRITE, dst, physical(src), len, 1, 0) : 0; }
int irxme::fill(u32 dst, int byte, u32 len)   { return simple(OP_FILL, dst, byte, len, 0, 0); }
int irxme::read_string(char *dst, u32 src, u32 max) { return simple(OP_READSTR, src, physical(dst), max, 0, 0); }
u32 irxme::dropped_events() { return mbox.dropped; }

int irxme::call(Call &k)
{
	Channel *c = begin();
	int r, i;
	c->a[0] = k.func;
	for (i = 0; i < 8; i++) {
		c->a[1 + i] = k.a[i];
		c->a[9 + i] = k.f[i];
		c->a[17 + i] = k.stack[i];
	}
	r = submit(c, OP_CALL);
	if (!r) {
		if (c->a[25]) r = ERR_FAULT;
		else { k.v0 = c->r[0]; k.v1 = c->r[1]; k.f0 = c->r[2]; }
	}
	end(c);
	return r;
}

// For plugins built with the C version of this SDK. New ones use the template.
extern "C" u32 irxme_call_simple(u32 func, u32 a0, u32 a1, u32 a2, u32 a3)
{
	Call k{ func, { a0, a1, a2, a3 }, {}, {}, 0, 0, 0 };
	return irxme::call(k) ? 0 : k.v0;
}

/* ---- EE heap ----------------------------------------------------------- */
static int insert_block(int at, u32 addr, u32 size)
{
	int i;
	if (n_blocks == MAX_BLOCKS) return ERR_FULL;
	for (i = n_blocks; i > at; i--) blocks[i] = blocks[i - 1];
	blocks[at].addr = addr; blocks[at].size = size;
	n_blocks++;
	return 0;
}
u32 irxme::alloc(u32 size)
{
	u32 at = game.heap(), end_, r = 0;
	int i;
	if (!size || size > game.heap_end() - game.heap()) return 0;
	size = (size + 15) & ~15;
	WaitSema(api_lock);
	for (i = 0; i <= n_blocks; i++) {
		end_ = i < n_blocks ? blocks[i].addr : game.heap_end();
		if (end_ >= at && end_ - at >= size) {
			if (!insert_block(i, at, size)) r = at;
			break;
		}
		if (i < n_blocks) at = blocks[i].addr + blocks[i].size;
	}
	SignalSema(api_lock);
	return r;
}
int irxme::reserve(u32 addr, u32 size)
{
	int i, r = 0;
	size = (size + (addr & 15) + 15) & ~15;
	addr &= ~15;
	if (addr < game.heap() || addr >= game.heap_end() || size > game.heap_end() - addr) return ERR_ARG;
	WaitSema(api_lock);
	for (i = 0; i < n_blocks && blocks[i].addr < addr + size; i++)
		if (blocks[i].addr + blocks[i].size > addr) { r = ERR_FULL; break; }
	if (!r) r = insert_block(i, addr, size);
	SignalSema(api_lock);
	return r;
}
int irxme::free(u32 addr)
{
	int i, r = ERR_ARG;
	WaitSema(api_lock);
	for (i = 0; i < n_blocks; i++)
		if (blocks[i].addr == addr) {
			for (n_blocks--; i < n_blocks; i++) blocks[i] = blocks[i + 1];
			r = 0;
			break;
		}
	SignalSema(api_lock);
	return r;
}

/* ---- hooks ------------------------------------------------------------- */
static int add_hook(u32 addr, u32 flags, Callback *pre, Callback *post, void *user, u32 native, u32 slot)
{
	int id, r;
	WaitSema(api_lock);
	for (id = 0; id < MAX_HOOKS && hooks[id].used; id++) ;
	if (id < MAX_HOOKS) {
		hooks[id].pre = pre; hooks[id].post = post; hooks[id].user = user;
		hooks[id].used = 1;
	}
	SignalSema(api_lock);
	if (id == MAX_HOOKS) return ERR_FULL;
	r = simple(OP_HOOK, id, addr, flags, native, slot);
	if (r < 0) { hooks[id].used = 0; printf("[irxme] hook %08x failed: %x\n", (int)addr, r); return r; }
	return id;
}
int irxme::hook(u32 func, Callback *pre, Callback *post, void *user)
{
	if (!pre && !post) return ERR_ARG;
	return add_hook(func, (pre ? u32{HOOK_PRE} : 0) | (post ? u32{HOOK_POST} : 0), pre, post, user, 0, 0);
}
int irxme::hook_instruction(u32 addr, Callback *cb, void *user)
{
	return cb ? add_hook(addr, HOOK_PRE | HOOK_MID, cb, 0, user, 0, 0) : ERR_ARG;
}
int irxme::hook_native(u32 func, u32 repl, u32 slot)
{
	return add_hook(func, HOOK_NATIVE, 0, 0, 0, repl, slot);
}
int irxme::unhook(int id)
{
	int r;
	if (id < 0 || id >= MAX_HOOKS || !hooks[id].used) return ERR_ARG;
	r = simple(OP_UNHOOK, id, 0, 0, 0, 0);
	if (!r) hooks[id].used = 0;
	return r;
}
u32 irxme::temporary_string(Context &ctx, const char *s)
{
	u32 n = strlen(s) + 1, used = ctx.channel->scratch, at;
	if (n > FRAME_SCRATCH || used + n > FRAME_SCRATCH) return 0;
	at = ctx.frame + FRAME_SCRATCH_OFFSET + used;
	if (write(at, s, n)) return 0;
	ctx.channel->scratch = used + ((n + 3) & ~3);
	return at;
}
int irxme::on_frame(void (*cb)(void *), void *user)
{
	int i, r = ERR_FULL;
	WaitSema(api_lock);
	for (i = 0; i < MAX_FRAME; i++)
		if (!frames[i].cb) { frames[i].user = user; frames[i].cb = cb; mbox.frame_on = 1; r = 0; break; }
	SignalSema(api_lock);
	return r;
}

/* ---- code that comes and goes ------------------------------------------ */
u32 irxme::find(u32 from, u32 to, const Pattern *pattern, int count)
{
	Channel *c = begin();
	u32 at;
	c->a[0] = from; c->a[1] = to; c->a[2] = physical(pattern); c->a[3] = count;
	at = submit(c, OP_FIND) ? 0 : c->r[0];
	end(c);
	return at;
}
static void (*changed[8])(u32);
static void after_code_change(Context &x)
{
	Channel *c = begin();
	u32 gone[2] = { 0, 0 };
	c->a[0] = game.code_start; c->a[1] = game.code_end;
	if (!submit(c, OP_FORGET)) { gone[0] = c->r[0]; gone[1] = c->r[1]; }
	end(c);
	for (int id = 0; id < MAX_HOOKS; id++) if (gone[id >> 5] >> (id & 31) & 1) hooks[id].used = 0;
	for (auto cb : changed) if (cb) cb(x.r[V0]);
}
int irxme::on_code_change(void (*cb)(u32))
{
	int i, r;
	if constexpr (game.code_loader == 0) return ERR_ARG;
	for (i = 0; i < 8 && changed[i]; i++) ;
	if (i == 8) return ERR_FULL;
	if (i == 0 && (r = hook(game.code_loader, nullptr, after_code_change)) < 0) return r;
	changed[i] = cb;
	cb(0);
	return 0;
}

static void (*loaded[4])();
int irxme::on_loaded(void (*cb)())
{
	for (auto &l : loaded) if (!l) { l = cb; return 0; }
	return ERR_FULL;
}

/* ---- threads ----------------------------------------------------------- */
static void worker(void *arg)
{
	int n = (int)arg, i;
	Channel *c = &mbox.ch[n];
	for (;;) {
		SleepThread();
		while (c->ev_seq != c->ev_done) {
			u32 seq = c->ev_seq;
			if (c->ev_kind == EV_FRAME) {
				for (i = 0; i < MAX_FRAME; i++)
					if (frames[i].cb) frames[i].cb(frames[i].user);
			} else if (c->ev_hook < MAX_HOOKS && hooks[c->ev_hook].used) {
				Hook *h = &hooks[c->ev_hook];
				Callback *fn = c->ev_kind == EV_POST ? h->post : h->pre;
				Context x{ c->gpr, c->fpr, c->ev_frame, h->user, c->cookie, c->skip, c };
				if (fn) fn(x);
			}
			c->ev_done = seq;
		}
	}
}
/* The EE has no way to interrupt us without going through the game's SIF
 * setup, so one light thread watches the mailbox. */
/* The EE stopped waiting for us. Say what everyone was doing. */
static Mailbox snap;
static void post_mortem(void)
{
	int i;
	printf("[irxme] the EE gave up waiting, mods are now off (vblank %d)\n", snap.vblank);
	for (i = 0; i < CHANNELS; i++) {
		Channel *c = &snap.ch[i];
		printf("[irxme]  ch%d event %d/%d kind %d hook %d, request %d/%d op %x\n",
		       i, c->ev_done, c->ev_seq, c->ev_kind, c->ev_hook, c->rq_ack, c->rq_seq, c->op);
	}
}
static void dispatcher(void *arg)
{
	u32 seen[CHANNELS];
	int i;
		memset(seen, 0, sizeof(seen));
	for (;;) {
		for (i = 1; i < CHANNELS; i++)
			if (mbox.ch[i].ev_seq != seen[i]) {
				seen[i] = mbox.ch[i].ev_seq;
				WakeupThread(worker_tid[i]);
			}
		if (mbox.dead) { int k; CpuSuspendIntr(&k); for (i = 0; i < (int)sizeof(mbox) / 4; i++) ((u32 *)&snap)[i] = ((volatile u32 *)&mbox)[i]; CpuResumeIntr(k); post_mortem(); ExitDeleteThread(); }
		DelayThread(POLL_US);
	}
}
static char list[2048], path[128];

/* Plugins carry "IRXME=<id>" (irxme.h). Returns 0 and the other id when
 * the file was built for a different game. No tag means any game. */
static int right_game(const char *file, char *other, int max)
{
	static const char tag[] = "IRXME=";
	static char buf[1024 + 1];
	int fd = open(file, O_RDONLY), n, i, k, m = 0, o = -1, r = 1;
	if (fd < 0) return 1;            /* LoadStartModule will complain */
	while (r && (n = read(fd, buf, sizeof(buf) - 1)) > 0)
		for (i = 0; i < n; i++) {
			char c = buf[i];
			if (o >= 0) {            /* inside the id */
				if (o < max) other[o] = c;
				if (c && ++o < max) continue;
				other[max - 1] = 0;
				r = !strcmp(other, IRXME_GAME_ID);
				o = -1; m = 0;
				if (!r) break;
			} else {                 /* no prefix of the tag repeats inside it */
				k = c == tag[m] ? m + 1 : c == tag[0];
				m = k;
				if (m == sizeof(tag) - 1) o = 0;
			}
		}
	close(fd);
	return r;
}
static void load_plugins(void *arg)
{
	int fd, n = 0, r, res;
	char *p, *e, *a, other[32];
		/* On a console the core is in place long before the game gets to the
	 * loader. A plugin that made a request now would block the module
	 * loader, which the game still needs to get there. */
	while (!mbox.alive) DelayThread(1000);
	fd = open(ROOT "plugins.txt", O_RDONLY);
	if (fd >= 0) {
		n = read(fd, list, sizeof(list) - 1);
		close(fd);
	} else
		printf("[irxme] cannot open " ROOT "plugins.txt" "\n");
	list[n > 0 ? n : 0] = 0;
	for (p = list; *p; p = e) {
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		for (e = p; *e && *e != '\n'; e++) ;
		if (*e) *e++ = 0;
		for (a = p + strlen(p); a > p && (a[-1] == ' ' || a[-1] == '\t' || a[-1] == '\r'); ) *--a = 0;
		if (!*p || *p == '#') continue;
		/* "name.irx arg1 arg2": arguments become a NUL-separated block */
		for (a = p; *a && *a != ' '; a++) ;
		n = 0;
		if (*a) {
			*a++ = 0;
			n = strlen(a) + 1;
			for (r = 0; r < n; r++) if (a[r] == ' ') a[r] = 0;
		}
		if (strlen(p) + sizeof(ROOT) > sizeof(path)) continue;
		strcpy(path, ROOT);
		strcat(path, p);
		if (!right_game(path, other, sizeof(other))) {
			printf("[irxme] %s: not loaded, it was built for %s and this is " IRXME_GAME_ID "\n", p, other);
			continue;
		}
		res = 0;
		r = LoadStartModule(path, n, n ? a : 0, &res);
		if (r < 0) printf("[irxme] %s: load failed (%d)\n", p, r);
		else printf("[irxme] %s: %s\n", p, (res & 3) == MODULE_NO_RESIDENT_END ? "done, unloaded" : "loaded");
	}
	for (auto cb : loaded) if (cb) cb();
	mbox.boot_done = 1;
	ExitDeleteThread();
}
static int spawn(void (*fn)(void *), int stack, int prio, void *arg)
{
	iop_thread_t t;
	int id;
	t.attr = TH_C; t.option = 0; t.thread = fn; t.stacksize = stack; t.priority = prio;
	id = CreateThread(&t);
	if (id > 0 && arg != (void *)-1) StartThread(id, arg);
	return id;
}

extern "C" int _start(int argc, char *argv[])
{
	SifDmaTransfer_t d;
	iop_sema_t s;
	int i, tr, st, tid;
	if (argc > 1 && strcmp(argv[1], IRXME_GAME_ID)) {
		printf("[irxme] wrong game: loader is for %s, this core for " IRXME_GAME_ID "\n", argv[1]);
		return MODULE_NO_RESIDENT_END;
	}
	if (RegisterLibraryEntries(&irxme_exports)) return MODULE_NO_RESIDENT_END;

	s.attr = 1; s.option = 0; s.initial = 1; s.max = 1;
	ch0_lock = CreateSema(&s);
	api_lock = CreateSema(&s);
	for (i = 1; i < CHANNELS; i++) {
		worker_tid[i] = spawn(worker, 0x1000, PRIORITY, (void *)-1);
		if (worker_tid[i] <= 0) goto nomem;
		StartThread(worker_tid[i], (void *)i);
	}
	if (spawn(dispatcher, 0x600, PRIORITY - 1, 0) <= 0) goto nomem;
	tid = spawn(load_plugins, 0x1000, PRIORITY + 1, (void *)-1);
	if (tid <= 0) goto nomem;

	mbox.magic = MAGIC;
	reinterpret_cast<AgentHeader *>(agent)->mbox_iop = physical(&mbox);
	if (!sceSifCheckInit()) sceSifInit();
	d.src = agent; d.dest = (void *)game.agent(); d.size = sizeof(agent); d.attr = 0;
	CpuSuspendIntr(&st);
	tr = sceSifSetDma(&d, 1);
	CpuResumeIntr(st);
	while (sceSifDmaStat(tr) >= 0) DelayThread(100);

	printf("[irxme] core ready for " IRXME_GAME_ID ", mailbox at %x\n", (int)physical(&mbox));
	StartThread(tid, 0);
	return MODULE_RESIDENT_END;
nomem:
	printf("[irxme] not enough IOP memory\n");
	return MODULE_RESIDENT_END; /* some threads may already be running */
}
