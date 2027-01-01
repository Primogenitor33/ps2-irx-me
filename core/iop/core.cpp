// irxme.irx - uploads the EE agent, exports the irxme library, loads plugins.
#define IRXME_NO_TAG
#include <irxme.hpp>
#include <irxme/ram.hpp>
#include <irxme/clean_start.hpp>
extern "C" {
#include <thbase.h>
#include <thsemap.h>
#include <intrman.h>
#include <sifman.h>
#include <modload.h>
#include <ioman.h>
#include <sysmem.h>
#include <sysclib.h>
}
using namespace irxme;

extern "C" irx_export_table irxme_exports;          // exports.cpp

alignas(64) static unsigned char agent[] = {
#embed "agent.bin"
};
// Once the agent is on the EE its memory here is used again: first for buffers that
// are needed for a moment only, the rest for tables that have to grow.
constexpr int LIST_SIZE = 2048, TEXT_SIZE = 1024;
static char *const list = reinterpret_cast<char *>(agent);           // plugins.txt
static char *const buf = list + LIST_SIZE;                           // for whoever loads a plugin
static Mailbox &snap = *reinterpret_cast<Mailbox *>(buf + TEXT_SIZE);  // only when everything is over
static u32 pool = LIST_SIZE + TEXT_SIZE + sizeof(Mailbox);
static_assert(sizeof(agent) > LIST_SIZE + TEXT_SIZE + sizeof(Mailbox));
static void *take(u32 size)
{
	size = (size + 7) & ~7;
	if (pool + size > sizeof(agent)) return AllocSysMemory(0, size, nullptr);
	void *p = agent + pool;
	pool += size;
	return p;
}
static void give(void *p, u32 size)
{
	size = (size + 7) & ~7;
	if (p < agent || p >= agent + sizeof(agent)) FreeSysMemory(p);
	else if (p == agent + pool - size) pool -= size;             // only what was taken last can be used again
}

IRX_ID("irxme", 1, 1);

/* To the log, and to a plugin that wants to show it. */
static void (*listener)(const char *);
static __attribute__((noinline)) void say_text(const char *s)
{
	printf("%s", s);
	if (listener) listener(s);
}
/* Not with vsprintf(): older consoles don't have it. */
template <class... A> static __attribute__((noinline)) void say(const char *format, A... values)
{
	char s[192];
	sprintf(s, format, values...);
	say_text(s);
}
void irxme::on_message(void (*cb)(const char *)) { listener = cb; }

#define ROOT "host:irxme/" IRXME_GAME_ID "/"
constexpr int PRIORITY = 40;
constexpr int POLL_US = 200;             // hook latency vs. IOP load

// The EE writes straight into IOP RAM, and the IOP's data cache doesn't notice. So the mailbox is only used
// through uncached addresses, and what the EE wrote into a caller's buffer is put into the cache again.
alignas(64) static Mailbox mailbox;
template <class T> static T *uncached(T *p) { return reinterpret_cast<T *>(reinterpret_cast<u32>(p) | 0xA0000000); }
#define mbox (*uncached(&mailbox))
static void refresh(void *to, u32 len)
{
	volatile u8 *p = static_cast<volatile u8 *>(to);
	for (; len && (reinterpret_cast<u32>(p) & 3); p++, len--) *p = *uncached(p);
	for (; len >= 4; p += 4, len -= 4) *reinterpret_cast<volatile u32 *>(p) = *uncached(reinterpret_cast<volatile u32 *>(p));
	for (; len; p++, len--) *p = *uncached(p);
}
static int worker_tid[CHANNELS], ch0_lock, api_lock, hook_lock;


// A table that grows, a part at a time. Items never move, so callbacks can run
// from it while another plugin adds to it.
template <class T, int N> class Table {
	struct Part { T item[N]; Part *next; } first{};
	int room = N;
public:
	int size() const { return room; }
	T *at(int i)
	{
		if (i < 0 || i >= room) return nullptr;
		Part *p = &first;
		for (; i >= N; i -= N) p = p->next;
		return &p->item[i];
	}
	bool grow()
	{
		Part *p = static_cast<Part *>(take(sizeof(Part))), *last = &first;
		if (!p) return false;
		memset(p, 0, sizeof(*p));
		while (last->next) last = last->next;
		last->next = p;
		room += N;
		return true;
	}
	void undo()                                     // takes back a grow() nobody has used yet
	{
		Part *p = &first;
		while (p->next && p->next->next) p = p->next;
		give(p->next, sizeof(Part));
		p->next = nullptr;
		room -= N;
	}
	// The first item that is free, after growing if necessary. nullptr: no memory.
	template <class F> T *find(F free)
	{
		for (int i = 0; i < room; i++) if (T *t = at(i); free(*t)) return t;
		return grow() ? at(room - N) : nullptr;
	}
};
struct Hook { bool used; Callback *pre, *post; void *user; };
struct Frame { void (*cb)(void *); void *user; };
static Table<Hook, HOOKS_PER_PART> hooks;
static Table<Frame, 8> frames;
static Table<void (*)(u32), 8> changed;
static Table<void (*)(), 8> loaded;
static Table<u32, 16> ram_changed;                   /* RamInfo of those that want to know about new code */
static struct Block { u32 addr, size; } *blocks;     /* sorted by address */
static int room_blocks;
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

int irxme::read(void *dst, u32 src, u32 len)
{
	const int r = len ? simple(OP_READ, src, physical(dst), len, 0, 0) : 0;
	if (r >= 0) refresh(dst, len);
	return r;
}
int irxme::write(u32 dst, const void *src, u32 len) { return len ? simple(OP_WRITE, dst, physical(src), len, 0, 0) : 0; }
int irxme::patch_code(u32 dst, const void *src, u32 len) { return len ? simple(OP_WRITE, dst, physical(src), len, 1, 0) : 0; }
int irxme::fill(u32 dst, int byte, u32 len)   { return simple(OP_FILL, dst, byte, len, 0, 0); }
int irxme::read_string(char *dst, u32 src, u32 max)
{
	const int r = simple(OP_READSTR, src, physical(dst), max, 0, 0);
	if (r >= 0) refresh(dst, r + 1);
	return r;
}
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
	if (n_blocks == room_blocks) {
		Block *more = static_cast<Block *>(take((room_blocks + 64) * sizeof(Block)));
		if (!more) return ERR_FULL;
		memcpy(more, blocks, n_blocks * sizeof(Block));
		if (blocks) give(blocks, room_blocks * sizeof(Block));
		blocks = more;
		room_blocks += 64;
	}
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
// Another part for the tables on both sides. The EE's comes from the memory for
// plugins; if that is nearly full, without room for more calls in progress.
static bool grow_hooks()
{
	constexpr u32 table = 64 + HOOKS_PER_PART * HOOK_SIZE;
	int slots = SLOTS_PER_PART;
	if (!hooks.grow()) return false;
	u32 at = irxme::alloc(table + slots * SLOT_SIZE);
	if (!at) { slots = 0; at = irxme::alloc(table); }
	if (at && simple(OP_GROW, at, slots, 0, 0, 0) == 0) return true;
	if (at) irxme::free(at);
	hooks.undo();
	return false;
}
static int add_hook(u32 addr, u32 flags, Callback *pre, Callback *post, void *user, u32 native, u32 slot)
{
	Hook *h = nullptr;
	int id, r;
	WaitSema(hook_lock);
	for (id = 0; id < hooks.size() && hooks.at(id)->used; id++) ;
	if (id < hooks.size() || grow_hooks()) {
		h = hooks.at(id);
		h->pre = pre; h->post = post; h->user = user;
		h->used = true;
	}
	r = h ? simple(OP_HOOK, id, addr, flags, native, slot) : ERR_FULL;
	if (h && r < 0) h->used = false;
	SignalSema(hook_lock);
	if (r < 0) { printf("[irxme] hook %08x failed: %x\n", (int)addr, r); return r; }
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
	Hook *h = hooks.at(id);
	if (!h || !h->used) return ERR_ARG;
	r = simple(OP_UNHOOK, id, 0, 0, 0, 0);
	if (!r) h->used = false;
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
	WaitSema(api_lock);
	Frame *f = frames.find([](Frame &x) { return !x.cb; });
	if (f) { f->user = user; f->cb = cb; mbox.frame_on = 1; }
	SignalSema(api_lock);
	return f ? 0 : ERR_FULL;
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
// A copy the EE can read in one piece. False: the name is too long.
static bool named(char (&to)[PUBLISHED_NAME], const char *name)
{
	const u32 length = strlen(name);
	if (length >= sizeof(to)) return false;
	memcpy(to, name, length + 1);
	return true;
}
int irxme::publish(const char *name, u32 at)
{
	char n[PUBLISHED_NAME] __attribute__((aligned(4)));
	if (!named(n, name)) return ERR_ARG;
	if (at && irxme::published(name) == at) return 0;
	const u32 copy = alloc(sizeof(n));
	if (!copy) return ERR_FULL;
	int r = irxme::write(copy, n, sizeof(n));
	if (!r) r = simple(OP_PUBLISH, copy, at, 0, 0, 0);
	if (r) irxme::free(copy);
	return r;
}
u32 irxme::published(const char *name)
{
	char n[PUBLISHED_NAME] __attribute__((aligned(4)));
	if (!named(n, name)) return 0;
	const int r = simple(OP_PUBLISHED, physical(n), 0, 0, 0, 0);
	return r > 0 ? r : 0;                                     // an error is negative, no address is
}
static void run_ram(const char *name, u32 info, u32 function, u32 argument);
static void after_code_change(Context &x)
{
	simple(OP_FORGET, game.code_start, game.code_end, 0, 0, 0);
	WaitSema(hook_lock);
	for (int first = 0; first < hooks.size(); first += 32) {
		u32 gone = simple(OP_GONE, first, 0, 0, 0, 0);
		if (!mbox.dead) for (int i = 0; i < 32; i++) if (gone >> i & 1) hooks.at(first + i)->used = false;
	}
	SignalSema(hook_lock);
	for (int i = 0; i < changed.size(); i++) if (auto cb = *changed.at(i)) cb(x.r[V0]);
	for (int i = 0; i < ram_changed.size(); i++)
		if (u32 info = *ram_changed.at(i)) run_ram("plugin", info, get<u32>(info + __builtin_offsetof(RamInfo, changed)), x.r[V0]);
}
static int watch_code()
{
	static bool hooked;
	if constexpr (game.code_loader == 0) return ERR_ARG;
	if (!hooked) if (int r = hook(game.code_loader, nullptr, after_code_change); r < 0) return r;
	hooked = true;
	return 0;
}
int irxme::on_code_change(void (*cb)(u32))
{
	if (int r = watch_code(); r < 0) return r;
	WaitSema(api_lock);
	auto place = changed.find([](auto &c) { return !c; });
	if (place) *place = cb;
	SignalSema(api_lock);
	if (!place) return ERR_FULL;
	cb(0);
	return 0;
}

/* ---- plugins that live in main RAM ------------------------------------- */
// Runs one of the plugin's functions, then places the hooks it asked for.
static void run_ram(const char *name, u32 info, u32 function, u32 argument)
{
	RamInfo i;
	RamRequest q;
	call(function, argument);
	if (irxme::read(&i, info, sizeof(i)) < 0) return;
	if (i.requested > i.room) printf("[irxme] %s wants %d hooks at once, only %d were placed. Raise IRXME_MAX_REQUESTS\n", name, (int)i.requested, (int)i.room);
	for (u32 n = 0; n < i.requested && n < i.room; n++)
		if (irxme::read(&q, (u32)i.requests + n * sizeof(q), sizeof(q)) == 0) hook_native(q.at, q.function, q.slot);
	put(info + __builtin_offsetof(RamInfo, requested), 0u);
}
// Loads the file in small pieces, so that nothing but the file handle is ever
// needed on this side. text: a buffer of TEXT_SIZE bytes.
static void load_ram(const char *file, const char *name, const char *arguments, u8 *text)
{
	RamFile h;
	RamInfo i;
	u32 block = 0, image, at, left;
	const char *problem = "the file is damaged";
	int fd = open(file, O_RDONLY), n;
	if (fd < 0) { say("[irxme] %s: load failed (%d)\n", name, fd); return; }
	if (::read(fd, &h, sizeof(h)) != sizeof(h) || h.magic != RAM_MAGIC || h.info + sizeof(i) > h.memory) goto failed;
	h.game[sizeof(h.game) - 1] = 0;
	if (h.game[0] && strcmp(h.game, IRXME_GAME_ID)) { problem = "it was built for another game"; goto failed; }
	if (h.api > RAM_API) { problem = "it needs a newer version of irxme.irx"; goto failed; }
	left = h.image + h.patches;
	block = alloc((left > h.memory ? left : h.memory) + 48);
	if (!block) { problem = "not enough main RAM for plugins is left"; goto failed; }
	image = (block + 63) & ~63;
	for (at = image; left; at += n, left -= n) {
		n = ::read(fd, text, left < TEXT_SIZE ? left : TEXT_SIZE);
		if (n <= 0 || irxme::write(at, text, n) < 0) goto failed;
	}
	for (left = h.relocations; left; left -= n) {
		n = left < TEXT_SIZE / 8 ? left : TEXT_SIZE / 8;
		if (::read(fd, text, n * 8) != n * 8 || simple(OP_RELOCATE, image, physical(text), n, 0, 0) < 0) goto failed;
	}
	if (simple(OP_PLACE, h.patches ? image + h.image : 0, 0, 0, 0, 0) < 0) { problem = "a patch is outside the game's memory"; goto failed; }
	close(fd);
	fill(image + h.image, 0, h.memory - h.image);
	at = image + h.info;
	if (irxme::read(&i, at, sizeof(i)) < 0 || simple(OP_ATTACH, at, 0, 0, 0, 0) < 0) return;
	n = strlen(arguments) + 1;
	if ((u32)n <= i.arguments_size) irxme::write((u32)i.arguments, arguments, n);
	run_ram(name, at, (u32)i.start, 0);
	if (i.changed) {
		WaitSema(api_lock);
		u32 *place = ram_changed.find([](u32 x) { return !x; });
		if (place) *place = at;
		SignalSema(api_lock);
		if (watch_code() < 0 || !place) say("[irxme] %s: can't tell it about new code in this game\n", name);
		run_ram(name, at, (u32)i.changed, 0);
	}
	say("[irxme] %s: loaded, %d bytes of main RAM\n", name, (int)h.memory);
	return;
failed:
	close(fd);
	if (block) irxme::free(block);
	say("[irxme] %s: not loaded, %s\n", name, problem);
}

int irxme::on_loaded(void (*cb)())
{
	WaitSema(api_lock);
	auto place = loaded.find([](auto &c) { return !c; });
	if (place) *place = cb;
	SignalSema(api_lock);
	return place ? 0 : ERR_FULL;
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
				for (i = 0; i < frames.size(); i++)
					if (Frame *f = frames.at(i); f->cb) f->cb(f->user);
			} else if (Hook *h = hooks.at(c->ev_hook); h && h->used) {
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
// Mods that miss something should not have to guess why. At most five times a second.
static void report()
{
	static u32 rounds, missed, dropped;
	if (++rounds < 200000 / POLL_US) return;
	rounds = 0;
	if (mbox.missed != missed) {
		printf("[irxme] %d hooked calls ran without the mods' code: too many at the same time\n", (int)(mbox.missed - missed));
		missed = mbox.missed;
	}
	if (mbox.dropped != dropped) {
		printf("[irxme] %d callbacks were skipped: too many at the same time\n", (int)(mbox.dropped - dropped));
		dropped = mbox.dropped;
	}
}
/* ---- files for plugins in main RAM ------------------------------------- */
// The data goes through buf in small pieces. Nothing here takes memory before the first request.
static int move_file(const FileRequest &r)
{
	char p[sizeof(r.name) + 8] = "host:";
	u32 done = 0;
	int fd, n = 0;
	strcat(p, r.name);
	if (r.saving) for (char *c = p + 5; *c; c++) if (*c == '/' && c > p + 5) { *c = 0; mkdir(p); *c = '/'; }   // PCSX2 needs the folder
	fd = open(p, r.saving ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY);
	if (fd < 0) return fd;
	while (done < r.size) {
		const u32 part = r.size - done < TEXT_SIZE ? r.size - done : TEXT_SIZE;
		if (r.saving) {
			if ((n = irxme::read(buf, r.at + done, part)) < 0) break;
			n = ::write(fd, buf, part);
			if (n >= 0 && n < (int)part) n = -28;
		} else {
			n = ::read(fd, buf, part);
			if (n > 0) if (int e = irxme::write(r.at + done, buf, n); e < 0) n = e;
		}
		if (n <= 0) break;
		done += n;
	}
	int closed = close(fd);
	return n < 0 ? n : r.saving && closed < 0 ? closed : done;
}
static void file_worker(void *)
{
	FileRequest r;
	for (;;) {
		while (mbox.file_done != mbox.file_posted) {
			const u32 at = mbox.file[mbox.file_done % FILE_REQUESTS];
			int answer[2] = { ERR_FAULT, FILE_DONE };
			if (irxme::read(&r, at, sizeof(r)) >= 0) { r.name[sizeof(r.name) - 1] = 0; answer[0] = move_file(r); }
			irxme::write(at + __builtin_offsetof(FileRequest, result), answer, sizeof(answer));
			mbox.file_done = mbox.file_done + 1;
		}
		SleepThread();
	}
}
static int spawn(void (*fn)(void *), int stack, int prio, void *arg);
static void look_for_files()
{
	static int thread;
	static u32 seen;
	if (mbox.file_posted == seen || !mbox.boot_done) return;     // buf is in use until then
	if (thread <= 0) thread = spawn(file_worker, 0x1000, PRIORITY + 2, 0);
	else WakeupThread(thread);
	if (thread > 0) seen = mbox.file_posted;                       // no memory: try again, the game may free some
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
		report();
		look_for_files();
		if (mbox.dead) { int k; CpuSuspendIntr(&k); for (i = 0; i < (int)sizeof(mbox) / 4; i++) ((u32 *)&snap)[i] = ((volatile u32 *)&mbox)[i]; CpuResumeIntr(k); post_mortem(); ExitDeleteThread(); }
		DelayThread(POLL_US);
	}
}
static char path[128];

/* Plugins carry "IRXME=<id>" (irxme.h). Returns 0 and the other id when
 * the file was built for a different game. No tag means any game. */
static int right_game(const char *file, char *other, int max)
{
	static const char tag[] = "IRXME=";
	int fd = open(file, O_RDONLY), n, i, k, m = 0, o = -1, r = 1;
	if (fd < 0) return 1;            /* LoadStartModule will complain */
	while (r && (n = read(fd, buf, TEXT_SIZE)) > 0)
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
// The game's drivers load after us, and without them it can freeze. In some games there is room again once they are in
// place (Game::late_load), so what doesn't fit now waits for that.
static char waiting[256];                                    // name, number of bytes of arguments, arguments; an empty name at the end
static int waiting_used, waiting_need;
static int spare(bool late) { return (int)QueryTotalFreeMemSize() - (int)(late ? game.iop_needed_late : game.iop_reserve()) - waiting_need; }
int irxme::spare_iop_memory()
{
	const int now = spare(false) + waiting_need;
	return game.late_load && spare(true) < now ? spare(true) : now;
}
static int memory_for(const char *file)
{
	struct { u8 magic[28]; u32 programs; u8 rest[10]; u16 size, count; } elf;
	struct { u32 type, offset, address, physical, in_file, in_memory, flags, align; } part;
	int fd = open(file, O_RDONLY), needed = 2048;
	if (fd < 0) return 0;                /* LoadStartModule will complain */
	if (::read(fd, &elf, sizeof(elf)) == sizeof(elf))
		for (int i = 0; i < elf.count; i++) {
			lseek(fd, elf.programs + i * elf.size, SEEK_SET);
			if (::read(fd, &part, sizeof(part)) == sizeof(part) && part.type == 1) needed += part.in_memory;
		}
	close(fd);
	return needed;
}
static void load_irx(const char *name, char *arguments, int length)
{
	int res = 0;
	strcpy(path, ROOT);
	strcat(path, name);
	const int r = LoadStartModule(path, length, length ? arguments : 0, &res);
	if (r < 0) say("[irxme] %s: load failed (%d)\n", name, r);
	else say("[irxme] %s: %s\n", name, (res & 3) == MODULE_NO_RESIDENT_END ? "done, unloaded" : "loaded");
}
static void call_loaded()
{
	for (int i = 0; i < loaded.size(); i++) if (auto cb = *loaded.at(i)) { *loaded.at(i) = nullptr; cb(); }
}
static void drivers_in_place(Context &)
{
	if (!waiting_used) return;
	waiting_used = waiting_need = 0;
	for (char *p = waiting; *p; ) {
		char *arguments = p + strlen(p) + 2;
		const int length = static_cast<u8>(arguments[-1]);
		load_irx(p, arguments, length);
		p = arguments + length;
	}
	call_loaded();
}
// True if it can be loaded now. Otherwise says what happens to it.
static bool enough_memory(const char *name, const char *arguments, int length)
{
	const int needed = memory_for(path), left = irxme::spare_iop_memory(), size = strlen(name) + 2 + length;
	if (needed <= left) return true;
	if (game.late_load && needed <= spare(true) && length < 256 && waiting_used + size < (int)sizeof(waiting)
	    && (waiting_used || irxme::hook(game.late_load, drivers_in_place) >= 0)) {
		char *p = waiting + waiting_used;
		strcpy(p, name);
		p[strlen(name) + 1] = length;
		memcpy(p + strlen(name) + 2, arguments, length);
		waiting_used += size;
		waiting_need += needed;
		say("[irxme] %s: waits for the game's drivers\n", name);
		return false;
	}
	const int most = game.late_load && spare(true) > left ? spare(true) : left;
	say("[irxme] %s: not loaded, it needs %d KB and only %d KB of IOP memory are left for mods\n", name, (needed + 1023) / 1024, most > 0 ? most / 1024 : 0);
	return false;
}
static void load_plugins(void *arg)
{
	int fd, n = 0, r;
	char *p, *e, *a, other[32];
		/* On a console the core is in place long before the game gets to the
	 * loader. A plugin that made a request now would block the module
	 * loader, which the game still needs to get there. */
	while (!mbox.alive) DelayThread(1000);
	fd = open(ROOT "plugins.txt", O_RDONLY);
	if (fd >= 0) {
		n = read(fd, list, LIST_SIZE - 1);
		close(fd);
	} else
		say("[irxme] cannot open " ROOT "plugins.txt" "\n");
	list[n > 0 ? n : 0] = 0;
	for (p = list; *p; p = e) {
		if (mbox.dead) ExitDeleteThread();       // the game didn't wait any longer: it needs the memory now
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
		}
		if (strlen(p) + sizeof(ROOT) > sizeof(path)) continue;
		strcpy(path, ROOT);
		strcat(path, p);
		if (r = strlen(p); r > 4 && !strcmp(p + r - 4, ".ram")) {
			load_ram(path, p, n ? a : "", reinterpret_cast<u8 *>(buf));
			continue;
		}
		for (r = 0; r < n; r++) if (a[r] == ' ') a[r] = 0;
		if (!right_game(path, other, sizeof(other))) {
			say("[irxme] %s: not loaded, it was built for %s and this is " IRXME_GAME_ID "\n", p, other);
			continue;
		}
		if (enough_memory(p, a, n)) load_irx(p, a, n);
	}
	call_loaded();
	n = (int)QueryTotalFreeMemSize() - (int)game.iop_reserve();
	if (n < 0) say("[irxme] warning: mods took %d KB of IOP memory that the game may need\n", -n / 1024 + 1);
	else {
		u32 used = 0;
		for (int i = 0; i < n_blocks; i++) used += blocks[i].size;
		say("[irxme] left for more mods: %d KB of main RAM, %d KB of IOP memory\n", (int)(game.heap_end() - game.heap() - used) / 1024, (game.late_load ? spare(true) : n) / 1024);
	}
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
	clean_start("irxme");
	if (argc > 1 && strcmp(argv[1], IRXME_GAME_ID)) {
		printf("[irxme] wrong game: loader is for %s, this core for " IRXME_GAME_ID "\n", argv[1]);
		return MODULE_NO_RESIDENT_END;
	}
	if (RegisterLibraryEntries(&irxme_exports)) return MODULE_NO_RESIDENT_END;

	s.attr = 1; s.option = 0; s.initial = 1; s.max = 1;
	ch0_lock = CreateSema(&s);
	api_lock = CreateSema(&s);
	hook_lock = CreateSema(&s);
	for (i = 1; i < CHANNELS; i++) {
		worker_tid[i] = spawn(worker, 0x1000, PRIORITY, (void *)-1);
		if (worker_tid[i] <= 0) goto nomem;
		StartThread(worker_tid[i], (void *)i);
	}
	if (spawn(dispatcher, 0x800, PRIORITY - 1, 0) <= 0) goto nomem;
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
