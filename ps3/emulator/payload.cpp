// Our code in the PS3's PS2 emulator: ps2_netemu, build 17495, in the version patched by Cobra. patch.hpp puts it there.
//
// Two calls in Cobra's code lead here: the one that reads the disc, and the one that asks for the size of the disc image. Both functions have
// to keep Cobra's r2. Nothing here may need r2 itself: no variables, no texts, everything is at a fixed address.
#include "disc.hpp"

asm(".text\n\tb .irxme_size\n\tb .irxme_read");            // at the start of the finished code, where patch.hpp expects them

using discmap::u8; using discmap::u32; using discmap::u64;

/* Calls a function at an address: one of the emulator, which all need the same r2, or one of Cobra, which has ours. Not inline assembly in
   the functions below, because then the compiler doesn't know that they call something and gives them no stack of their own. */
extern "C" long irxme_emulator(u64 a, u64 b, u64 c, u64 d, u64 address, u64 e);      // e: the fifth parameter
extern "C" long irxme_cobra(u64 a, u64 b, u64 c, u64 d, u64 address);
asm(".globl .irxme_emulator\n.irxme_emulator:\n\tmflr 0\n\tstd 0, 16(1)\n\tstdu 1, -112(1)\n\tstd 2, 40(1)\n\tlis 2, 0x75\n\tori 2, 2, 0x1280\n"
    "\tmtctr 7\n\tmr 7, 8\n\tbctrl\n\tld 2, 40(1)\n\taddi 1, 1, 112\n\tld 0, 16(1)\n\tmtlr 0\n\tblr\n"
    ".globl .irxme_cobra\n.irxme_cobra:\n\tmflr 0\n\tstd 0, 16(1)\n\tstdu 1, -112(1)\n"
    "\tmtctr 7\n\tbctrl\n\taddi 1, 1, 112\n\tld 0, 16(1)\n\tmtlr 0\n\tblr\n"
    ".section .opd, \"aw\"\n.balign 8\n.globl irxme_emulator, irxme_cobra\n"
    "irxme_emulator: .quad .irxme_emulator, .TOC.@tocbase, 0\nirxme_cobra: .quad .irxme_cobra, .TOC.@tocbase, 0\n"
    ".type .irxme_emulator, @function\n.type .irxme_cobra, @function\n.text");
template <u32 ADDRESS> static inline long emulator(u64 a = 0, u64 b = 0, u64 c = 0, u64 d = 0, u64 e = 0) { return irxme_emulator(a, b, c, d, ADDRESS, e); }
template <u32 ADDRESS> static inline long cobra(u64 a, u64 b = 0, u64 c = 0, u64 d = 0) { return irxme_cobra(a, b, c, d, ADDRESS); }

struct Emulator {
	int open(const char *path) { return static_cast<int>(emulator<0x1ECC5C>(0, reinterpret_cast<u64>(path))); }
	void close(int f) { emulator<0x1ECB10>(static_cast<u64>(f)); }
	int read(int f, u64 at, u8 *to, int size) { return static_cast<int>(emulator<0x1ED5CC>(static_cast<u64>(f), at, reinterpret_cast<u64>(to), static_cast<u64>(size))); }
	int write(int f, u64 at, const u8 *from, int size) { return static_cast<int>(emulator<0x1ED458>(static_cast<u64>(f), at, reinterpret_cast<u64>(from), static_cast<u64>(size))); }
	int image(int f, u64 at, u8 *to, int size) { return static_cast<int>(cobra<0x3BDC>(static_cast<u64>(f), at, reinterpret_cast<u64>(to), static_cast<u64>(size))); }
};
/* Cobra's variables: +4 the disc image's path, empty if the game isn't one, +2056 the made-up first sector was read, +2064 the size. */
static volatile u8 *const game = reinterpret_cast<volatile u8 *>(0x3174478);
static discmap::State &state = *reinterpret_cast<discmap::State *>(0x3175480);      // patch.hpp makes the emulator clear it

/* ---- USB: the emulator has Sony's library for drivers (cellUsbd) in it, for controllers and Bluetooth. This adds one for drives.
   The library and the thread that reads the disc are on the same hardware thread, so its locks, which only keep interrupts away, are enough.
   Its callbacks run in between, whenever the emulator waits. */
struct Drive { volatile u32 device; int control, in, out; volatile u32 state; };      // state: 1 set up, 2 ready
struct Function { u64 address, toc, zero; };
struct Usb {
	Function probe, attach, detach, configured, done;
	u64 driver[4];                                          // name, probe, attach, detach
	u64 name;
	Drive drives[usbdisk::DRIVES];
	u8 setup[8];
	volatile u32 waiting, result, count;                     // waiting: the number of the transfer, 0 when it is done
	u32 number;
};
static Usb &usb = *reinterpret_cast<Usb *>(0x3175480 + sizeof(discmap::State) / 16 * 16 + 16);
static_assert(sizeof(discmap::State) / 16 * 16 + 16 + sizeof(Usb) <= 0x4000);      // STATE_END in patch.hpp

static inline u64 now() { u64 t; do asm volatile("mftb %0" : "=r"(t)); while (!static_cast<u32>(t)); return t; }      // the PS3 needs that
constexpr u64 SECOND = 79800000;
/* As the emulator itself waits for the hard drive (0x1ED6A8), with its timer and its signal, 0x40000000: until the signal, at most 10 ms. */
static void rest()
{
	emulator<0x111BFC>(12, now() + SECOND / 100, 0x73F160, 0);
	register u64 number asm("11") = 7;
	register u64 what asm("3") = 0x40000000;
	asm volatile("sc" : "+r"(number), "+r"(what) : : "0", "4", "5", "6", "7", "8", "9", "10", "12", "ctr", "lr", "xer", "cr0", "cr1", "cr5", "cr6", "cr7", "memory");
}
static void signal() { emulator<0x1EBAF8>(); }

static const u8 *descriptor(u32 device, const u8 *after, u32 type) { return reinterpret_cast<const u8 *>(emulator<0x855A8>(device, reinterpret_cast<u64>(after), type)); }
static const u8 *storage(u32 device)                      // the part of a device that is a drive
{
	const u8 *i = nullptr;
	for (u32 n = 0; n < 16 && (i = descriptor(device, i, 4)); n++) if (i[5] == 8 && i[6] == 6 && i[7] == 0x50) return i;      // SCSI, bulk only
	return nullptr;
}
extern "C" __attribute__((used)) long irxme_usb_probe(long device) { return storage(static_cast<u32>(device)) ? 0 : -1; }
extern "C" __attribute__((used)) void irxme_usb_configured(long result, long, Drive *d) { d->state = result ? 0 : 2; signal(); }
extern "C" __attribute__((used)) void irxme_usb_done(long result, long count, u64 number)
{
	if (usb.waiting != number) return;                       // one we don't wait for anymore
	usb.result = static_cast<u32>(result); usb.count = static_cast<u32>(count);
	usb.waiting = 0;
	signal();
}
extern "C" __attribute__((used)) long irxme_usb_attach(long id)
{
	const u32 device = static_cast<u32>(id);
	Drive *d = usb.drives;
	while (d < usb.drives + usbdisk::DRIVES && d->state) d++;
	const u8 *config = descriptor(device, nullptr, 2), *i = storage(device), *in = nullptr, *out = nullptr;
	if (d == usb.drives + usbdisk::DRIVES || !config || !i || i[3]) return -1;
	const u8 *e = i;
	for (u32 n = 0; n < i[4] && (e = descriptor(device, e, 5)); n++) if ((e[3] & 3) == 2) { if (e[2] & 0x80) in = e; else out = e; }
	if (!in || !out) return -1;
	d->control = static_cast<int>(emulator<0x85618>(device, 0));
	d->in = static_cast<int>(emulator<0x85618>(device, reinterpret_cast<u64>(in)));
	d->out = static_cast<int>(emulator<0x85618>(device, reinterpret_cast<u64>(out)));
	if (d->control < 0 || d->in < 0 || d->out < 0) return -1;
	d->device = device;
	d->state = 1;
	usb.setup[1] = 9; usb.setup[3] = config[5];              // SET_CONFIGURATION, its number as the PS3 has numbers
	if (!static_cast<int>(emulator<0x85538>(static_cast<u64>(d->control), reinterpret_cast<u64>(usb.setup), 0, reinterpret_cast<u64>(&usb.configured), reinterpret_cast<u64>(d)))) return 0;
	d->state = 0;
	return -1;
}
extern "C" __attribute__((used)) long irxme_usb_detach(long device)
{
	for (Drive *d = usb.drives; d < usb.drives + usbdisk::DRIVES; d++) if (d->state && d->device == static_cast<u32>(device)) d->state = 0;
	signal();
	return 0;
}
#define ADDRESS_OF(name) ({ u64 a; asm("lis %0, ." #name "@h\n\tori %0, %0, ." #name "@l" : "=b"(a)); a; })

struct Host : Emulator {
	bool usb_start()
	{
		usb.probe.address = ADDRESS_OF(irxme_usb_probe); usb.attach.address = ADDRESS_OF(irxme_usb_attach); usb.detach.address = ADDRESS_OF(irxme_usb_detach);
		usb.configured.address = ADDRESS_OF(irxme_usb_configured); usb.done.address = ADDRESS_OF(irxme_usb_done);
		usb.name = 0x6972786D65000000;                          // "irxme"
		usb.driver[0] = reinterpret_cast<u64>(&usb.name); usb.driver[1] = reinterpret_cast<u64>(&usb.probe);
		usb.driver[2] = reinterpret_cast<u64>(&usb.attach); usb.driver[3] = reinterpret_cast<u64>(&usb.detach);
		return !static_cast<int>(emulator<0x84F74>(reinterpret_cast<u64>(usb.driver)));      // no: USB isn't ready yet, we are asked again
	}
	u32 usb_drives()                                        // one bit for each. Waits a little for the first one
	{
		for (u64 end = now() + SECOND; ; rest()) {
			u32 ready = 0, busy = 0;
			for (u32 i = 0; i < usbdisk::DRIVES; i++) { ready |= (usb.drives[i].state == 2) << i; busy |= usb.drives[i].state == 1; }
			if ((ready && !busy) || now() > end) return ready;
		}
	}
	int usb_bulk(u32 drive, bool in, u8 *p, u32 size)        // how many bytes, or below 0
	{
		const Drive &d = usb.drives[drive];
		if (d.state != 2) return -1;
		if (!++usb.number) ++usb.number;
		usb.waiting = usb.number;
		const long r = emulator<0x854E0>(static_cast<u64>(in ? d.in : d.out), reinterpret_cast<u64>(p), size, reinterpret_cast<u64>(&usb.done), usb.number);
		if (static_cast<int>(r)) { usb.waiting = 0; return -1; }
		for (const u64 end = now() + 2 * SECOND; usb.waiting; rest()) if (d.state != 2 || now() > end) { usb.waiting = 0; return -1; }
		return usb.result ? -1 : static_cast<int>(usb.count);
	}
	const volatile u8 *memory() { return reinterpret_cast<const volatile u8 *>(0x400000000); }      // as the game's processor for drivers last wrote it back
	void pause() { for (const u64 end = now() + SECOND / 10; now() < end; ) rest(); }
	int open_map()                                          // a text would need r2
	{
		volatile u64 name[2];
		name[0] = 0x6972786D652F6469; name[1] = 0x73632E6D61700000;      // discmap::MAP
		return open(const_cast<const char *>(reinterpret_cast<volatile char *>(name)));
	}
};

/* In place of Cobra's function at 0x3FF8. about: what fstat fills in, the size is at +40. */
extern "C" __attribute__((section(".text.size"), used)) long irxme_size(u64 fd, u8 *about)
{
	const long result = cobra<0x3FF8>(fd, reinterpret_cast<u64>(about));
	if (static_cast<int>(result) < 0 || !game[4]) return result;
	Host host;
	volatile u64 *const size = reinterpret_cast<volatile u64 *>(0x3174478 + 2064);
	const u64 with_mods = discmap::Disc<Host>{ state, host }.start(static_cast<int>(fd), *size);
	*size = with_mods;
	*reinterpret_cast<volatile u64 *>(about + 40) = with_mods;
	return result;
}
/* In place of Cobra's function at 0x3BDC. */
extern "C" __attribute__((section(".text.read"), used)) long irxme_read(u64 fd, u64 at, u8 *to, u64 size)
{
	if (!game[4] || !*reinterpret_cast<volatile u32 *>(0x3174478 + 2056)) return cobra<0x3BDC>(fd, at, reinterpret_cast<u64>(to), size);
	Host host;
	return discmap::Disc<Host>{ state, host }.read(static_cast<int>(fd), at, to, static_cast<int>(size));
}
