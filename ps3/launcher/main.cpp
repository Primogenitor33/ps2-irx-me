// The PS3 launcher: TV, controller, the system's folder and webMAN, which starts the game.
//
// Everything that changes files is in core.hpp, what the screens show in screens.hpp.
#include <arpa/inet.h>
#include <cctype>
#include <io/pad.h>
#include <malloc.h>
#include <net/net.h>
#include <netinet/in.h>
#include <ppu-lv2.h>
#include <rsx/rsx.h>
#include <sys/socket.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <unistd.h>
#include "keystore.hpp"
#include "prepare.hpp"
#include "resign.hpp"
#include "screens.hpp"

asm(".section .rodata\n.balign 16\n"
    ".globl letters_raw\nletters_raw: .incbin \"ps3/launcher/look/letters.raw\"\n"
    ".globl ps2_raw\nps2_raw: .incbin \"ps3/launcher/look/ps2.raw\"\n"
    ".globl payload_raw\npayload_raw: .incbin \"build/payload.bin\"\n"      // our code for the emulator, built first
    ".globl kit_raw\nkit_raw: .incbin \"build/p3fes.kit\"\n.globl kit_end\nkit_end:\n"      // what goes onto the disc beside the mods
    ".globl payload_end\npayload_end:\n.previous");
extern "C" const unsigned char payload_raw[], payload_end[], kit_raw[], kit_end[];

constexpr char DATA[] = "/dev_hdd0/irxme", IMAGES[] = "/dev_hdd0/PS2ISO";
constexpr char SYSTEM_READ[] = "/dev_flash/ps2emu", SYSTEM_WRITE[] = "/dev_blind/ps2emu";      // the same place

static bool leaving;                                      // the player chose "Quit Game" in the PS3's own menu
static void system_event(u64 what, u64, void *) { if (what == SYSUTIL_EXIT_GAME) leaving = true; }

/* ---- TV: 720p if it can, otherwise our picture is scaled ------------------------- */
namespace tv {
static gcmContextData *context;
static u32 *buffers[2];
static int width, height, next;
static bool open()
{
	constexpr u32 SIZE = 1024 * 1024;
	void *shared = memalign(SIZE, SIZE);
	videoState state;
	videoResolution size;
	videoConfiguration wanted{};
	if (!shared || rsxInit(&context, 0x10000, SIZE, shared) || !context || videoGetState(0, 0, &state)) return false;
	wanted.resolution = videoGetResolutionAvailability(0, VIDEO_RESOLUTION_720, VIDEO_ASPECT_AUTO, 0) == 1 ? VIDEO_RESOLUTION_720 : state.displayMode.resolution;
	if (videoGetResolution(wanted.resolution, &size)) return false;
	width = size.width; height = size.height;
	wanted.format = VIDEO_BUFFER_FORMAT_XRGB;
	wanted.pitch = width * 4;
	if (videoConfigure(0, &wanted, nullptr, 0)) return false;
	gcmSetFlipMode(GCM_FLIP_VSYNC);
	for (int i = 0; i < 2; i++) {
		u32 offset;
		buffers[i] = static_cast<u32 *>(rsxMemalign(64, width * height * 4));
		if (!buffers[i] || rsxAddressToOffset(buffers[i], &offset) || gcmSetDisplayBuffer(i, offset, width * 4, width, height)) return false;
		std::memset(buffers[i], 0, width * height * 4);
	}
	gcmResetFlipStatus();
	return true;
}
static void show()
{
	using look::picture;
	u32 *to = buffers[next];
	if (width == look::W && height == look::H) std::memcpy(to, picture, sizeof(picture));
	else for (int y = 0; y < height; y++) {
		const u32 v = y * ((look::H - 1) * 256 / height), fy = v & 255;
		const u32 *a = picture[v >> 8], *b = picture[(v >> 8) + 1];
		for (int x = 0; x < width; x++) {
			const u32 u = x * ((look::W - 1) * 256 / width), i = u >> 8, fx = u & 255;
			auto between = [](u32 p, u32 q, u32 k) { return (((p & 0xFF00FF) * (256 - k) + (q & 0xFF00FF) * k) >> 8 & 0xFF00FF) | (((p & 0xFF00) * (256 - k) + (q & 0xFF00) * k) >> 8 & 0xFF00); };
			*to++ = between(between(a[i], a[i + 1], fx), between(b[i], b[i + 1], fx), fy);
		}
	}
	gcmResetFlipStatus();
	if (!gcmSetFlip(context, next)) { rsxFlushBuffer(context); gcmSetWaitFlip(context); }
	for (int i = 0; i < 500 && gcmGetFlipStatus(); i++) usleep(200);      // not forever
	next ^= 1;
}
}

/* ---- controller ------------------------------------------------------------------ */
/* The library has the same numbers for the arrows and the other buttons: they come in two different bytes. */
enum Press : u32 {
	PRESS_LEFT = PAD_CTRL_LEFT << 8, PRESS_RIGHT = PAD_CTRL_RIGHT << 8, PRESS_UP = PAD_CTRL_UP << 8, PRESS_DOWN = PAD_CTRL_DOWN << 8,
	PRESS_CROSS = PAD_CTRL_CROSS, PRESS_CIRCLE = PAD_CTRL_CIRCLE, PRESS_SQUARE = PAD_CTRL_SQUARE, PRESS_TRIANGLE = PAD_CTRL_TRIANGLE
};
static_assert(__builtin_popcount(PRESS_LEFT | PRESS_RIGHT | PRESS_UP | PRESS_DOWN | PRESS_CROSS | PRESS_CIRCLE | PRESS_SQUARE | PRESS_TRIANGLE) == 8);
static u32 pressed()                                      // once per press, of any controller
{
	static u32 held;
	u32 now = 0;
	padInfo info;
	ioPadGetInfo(&info);
	for (int i = 0; i < MAX_PADS; i++) {
		static padData data[MAX_PADS];
		if (!info.status[i]) { data[i] = {}; continue; }
		padData fresh{};
		if (!ioPadGetData(i, &fresh) && fresh.len > 0) data[i] = fresh;      // no data: nothing changed
		now |= (data[i].button[2] & 0xFF) << 8 | (data[i].button[3] & 0xFF);
	}
	const u32 result = now & ~held;
	held = now;
	if (result) look::shake();
	return result;
}
/* Draws until one of these buttons is pressed. */
template <class Draw> static u32 wait_for(u32 buttons, look::Mood mood, Draw draw)
{
	while (!leaving) {
		sysUtilCheckCallback();
		look::roll(mood);
		draw();
		tv::show();
		if (const u32 b = pressed() & buttons) return b;
	}
	return PRESS_CIRCLE;
}
static u32 ask(const char *title, const char *more, const char *cross, const char *circle, bool bad = false)
{
	return wait_for((cross ? PRESS_CROSS : 0) | (circle ? PRESS_CIRCLE : 0), bad ? look::IRKED : look::WAITING, [&] { launcher::message(title, more, cross, circle, bad); });
}
static void working(const char *title, const char *more) { for (int i = 0; i < 2; i++) { launcher::message(title, more, nullptr, nullptr); tv::show(); } }

/* ---- the system's folder ------------------------------------------------------------ */
/* /dev_flash can only be read. The same drive is opened once more for writing, and closed again right after. */
struct Writable {
	bool good;
	Writable()
	{
		lv2syscall8(837, reinterpret_cast<u64>("CELL_FS_IOS:BUILTIN_FLSH1"), reinterpret_cast<u64>("CELL_FS_FAT"), reinterpret_cast<u64>("/dev_blind"), 0, 0, 0, 0, 0);
		good = launcher::is_folder(SYSTEM_WRITE);               // it may have been open already
	}
	~Writable() { lv2syscall3(838, reinterpret_cast<u64>("/dev_blind"), 0, 1); }
};
static launcher::Emulator emulator() { return { launcher::string(SYSTEM_WRITE) + "/ps2_netemu.self", DATA }; }

/* ---- re-signing the emulator -------------------------------------------------------- */
// Fresh bytes for the new metadata keys. The timebase differs every boot; the keys only have to be valid and our own, and
// the signature is left zero, so this is enough - nothing depends on a system randomness call.
static void fill_random(selfcrypt::u8 *p, selfcrypt::u32 n)
{
	static selfcrypt::u64 counter = 0x9E3779B97F4A7C15ull;
	while (n) {
		selfcrypt::u64 tb;
		asm volatile("mftb %0" : "=r"(tb));
		const selfcrypt::u64 seed[3] = { tb, counter++, reinterpret_cast<selfcrypt::u64>(p) };
		selfcrypt::Sha1 s;
		s.add(reinterpret_cast<const selfcrypt::u8 *>(seed), sizeof(seed));
		selfcrypt::u8 h[20];
		s.done(h);
		const selfcrypt::u32 take = n < 20 ? n : 20;
		std::memcpy(p, h, take); p += take; n -= take;
	}
}

static std::vector<launcher::string> usb_drives()
{
	std::vector<launcher::string> found;
	for (char d = '0'; d < '8'; d++) if (launcher::is_folder(launcher::string("/dev_usb00") + d)) found.push_back(launcher::string("/dev_usb00") + d);
	return found;
}

// The scetool keyfile the player put on a USB drive, or "" if none of the drives has one.
static launcher::string usb_keyfile()
{
	static const char *const names[] = { "/irxme/keys", "/keys", "/irxme/keys.txt" };
	for (auto &drive : usb_drives()) for (const char *n : names) if (launcher::exists(drive + n)) return drive + n;
	return "";
}

/* ---- webMAN, a small web server on the PS3 itself ------------------------------------- */
static bool tell_webman(const launcher::string &image)      // returns when webMAN is done with it
{
	const launcher::string request = launcher::mount_request(image);
	if (netInitialize()) return false;
	const int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s < 0) return false;
	sockaddr_in to{};
	to.sin_family = AF_INET; to.sin_port = htons(80); to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	const timeval limit{ 20, 0 };
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	const bool good = !connect(s, reinterpret_cast<sockaddr *>(&to), sizeof(to)) && send(s, request.data(), request.size(), 0) == static_cast<int>(request.size());
	char answer[512];
	if (good) while (recv(s, answer, sizeof(answer), 0) > 0) ;
	close(s);
	return good;
}
LV2_SYSCALL ask_cobra(launcher::Mounted *m)
{
	lv2syscall2(8, 0x7023, reinterpret_cast<u64>(m));          // 0x7023: the state of the disc emulation
	return_to_user_prog(s32);
}
enum class Mount { YES, NO, UNKNOWN };
static Mount look_for(const launcher::string &image)        // for up to ten seconds
{
	for (int i = 0; i < 50 && !leaving; i++) {
		launcher::Mounted m;
		if (ask_cobra(&m)) return Mount::UNKNOWN;         // the player switched Cobra's system calls off
		if (m.is(image)) return Mount::YES;
		sysUtilCheckCallback();
		usleep(200000);
	}
	return Mount::NO;
}

int main()
{
	using namespace launcher;
	sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, nullptr);
	if (!tv::open()) return 1;
	ioPadInit(7);
	working("Looking around", "");
	make_folder(DATA);
	if (exists(string(SYSTEM_READ) + "/ps2_netemu.self.before") || exists(string(SYSTEM_READ) + "/ps2_netemu.self.irxme")) {
		Writable w;                                             // the power failed during the last change
		const Error e = w.good ? recover(emulator()) : "Can't open the system folder";
		if (e) ask(e, "The last change wasn't finished.\nPS2 games may not start.", "Go On", nullptr, true);
	}
	auto look_around = [] { return find(IMAGES, DATA, SYSTEM_READ, !usb_drives().empty()); };
	Found f = look_around();
	const char *says = "What now?";
	bool bad = false;
	while (!leaving) {
		const u32 b = wait_for(PRESS_CROSS | PRESS_SQUARE | PRESS_TRIANGLE | PRESS_CIRCLE | PRESS_LEFT | PRESS_RIGHT | PRESS_UP | PRESS_DOWN, bad ? look::IRKED : look::BORED, [&] { menu(f, says, bad); });
		says = "What now?"; bad = false;
		if (b & PRESS_CIRCLE) break;
		if (b & (PRESS_LEFT | PRESS_RIGHT)) {
			if (f.next(b & PRESS_RIGHT ? 1 : -1)) choose(f.image(), DATA);
			continue;
		}
		if (b & (PRESS_UP | PRESS_DOWN)) {
			if (!set_saves_on_usb(DATA, !f.on_usb)) { ask("Can't keep this setting", "Is the PS3's drive full?", nullptr, "Back", true); continue; }
			f.on_usb = !f.on_usb;
			f.drive = !usb_drives().empty();
			continue;
		}
		if (b & PRESS_CROSS) {
			if (f.images.empty()) { says = "Oh no."; bad = true; continue; }
			if (f.problem() && !(ask("Start without mods?", f.problem(), "Start", "Back") & PRESS_CROSS)) continue;
			if (f.problem()) {
				if (!forget_map(DATA)) { ask("Can't switch the mods off", "disc.map can't be deleted.", nullptr, "Back", true); continue; }
			} else {
				working("Preparing the mods", "This takes longer after a change.");
				const Error e = f.on_usb ? prepare_usb(games[0], usb_drive(games[0], usb_drives()), f.mods.folder, DATA) : prepare_overlay(f.mods.folder);
				if (e && !(ask(e, "Mods can't save then.", "Start", "Back", true) & PRESS_CROSS)) continue;
				if (e && f.on_usb) make_overlay(usb_copy(DATA));       // so that mods find what they saved the last time, or nothing
				const Prepared p = prepare_map(disclayout::Bytes(kit_raw, kit_end), __DATE__ " " __TIME__, f.image(), f.mods, DATA, f.on_usb);
				if (!p.error.empty()) { ask("Can't prepare the mods", p.error.c_str(), nullptr, "Back", true); continue; }
				if (!p.saves && !(ask("Mods can't save", "There is no room left for that on\nthis disc.", "Start", "Back") & PRESS_CROSS)) continue;
			}
			working("Starting", "");
			if (!tell_webman(f.image())) { ask("webMAN doesn't answer", "It has to be installed and running,\nbecause it starts the ISO.", nullptr, "Back", true); continue; }
			const Mount m = look_for(f.image());
			if (m == Mount::NO) { ask("The ISO isn't mounted", "webMAN answered, but the PS3\nhas no disc from this ISO.", nullptr, "Back", true); continue; }
			ask(m == Mount::YES ? "The game is ready" : "webMAN got the ISO", f.on_usb && f.drive && !f.problem() ? "Start it in the PS3's menu, where a\ndisc would be. Leave the USB drive in:\nmods save there while you play." : "Start it in the PS3's menu,\nwhere a disc would be.", "PS3 Menu", nullptr);
			break;
		}
		const bool restoring = b & PRESS_TRIANGLE;
		if (restoring ? !f.can_restore() : !f.can_install()) continue;
		const bool go = ask(restoring ? "Restore the original?" : "Patch the PS2 emulator?", restoring ? "PS2 games run without our patch then.\nDon't switch the PS3 off." : "A backup is made first.\nDon't switch the PS3 off\nuntil this is done.",
			restoring ? "Restore" : "Patch", "Back") & PRESS_CROSS;
		if (!go) continue;
		Error e = nullptr;
		if (restoring) {
			working("Restoring", "Don't switch the PS3 off.");
			Writable w;
			e = !w.good ? "Can't open the system folder" : restore(emulator());
		} else {
			// The LV2 key: kept from an earlier install, or read once from a scetool keyfile on a USB drive.
			u8 erk[32], riv[16];
			const string stock = string(SYSTEM_READ) + "/ps2_netemu.self";
			if (have_keys(DATA)) e = load_keys(DATA, erk, riv) ? nullptr : "Can't read the saved keys";
			else {
				working("Looking for keys", "");
				const string kf = usb_keyfile();
				e = kf.empty() ? "No keys on any USB drive" : import_keys(kf, stock, DATA, erk, riv);
			}
			if (!e) {                                              // decrypt, patch and re-sign on the console itself
				working("Patching", "Don't switch the PS3 off.");
				const string source = f.state == State::OURS ? emulator().backup() : stock;      // update re-patches the original
				e = make_patched_self(source, erk, riv, std::vector<u8>(payload_raw, payload_end), fill_random, f.patched);
			}
			if (!e) {
				Writable w;
				e = !w.good ? "Can't open the system folder" : install(emulator(), f.patched);
			}
		}
		if (e) {
			const char *hint = !restoring && std::strcmp(e, "No keys on any USB drive") == 0
				? "Put your scetool keys file on a USB\ndrive as irxme/keys, then try again."
				: "Nothing was changed.";
			ask(e, hint, nullptr, "Back", true);
		}
		f = look_around();
		says = e ? "Oh no." : "Done."; bad = e;
	}
	ioPadEnd();
	return 0;
}
