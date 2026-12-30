// File replacement in Persona 3 FES, and a comparison with TGE's original pnach.
#pragma once
#include "../../../tools/tests.hpp"
#include <algorithm>

namespace games::p3fes {
inline void checks(Tests &t)
{
	const std::vector<std::string> files{ "IRX/SOUND.IRX", "DATA/ROOT.BIN", "DATA/FIELD/A.BIN", "BTL/FIELD/A.BIN", "BTL/BATTLE/B.BIN",
		"DATA/SOUND/S.BIN", "BGM/M.ADX", "ENV/E/X.ADX", "C/Z.BIN", "data.cvm" };
	t.string_functions = { "inner", "fsSetDir", "cvFsOpen", "n5566d0", "n556790", "n556be8", "n557050", "cvFsAddDev" };
	auto simulate = [&](std::string_view plugins, const fs::path &pnach) { Machine m = t.machine(t.host(plugins, files), "hostfs", pnach); m.run(); return m; };

	Machine plain = simulate("", {}), m = simulate("hostfs.irx -v\n", t.early);
	const auto P = normal(plain.calls), N = normal(m.calls);
	std::cout << text(N).substr(1) << '\n';

	auto depth = [&](std::string_view plugins, const fs::path &pnach) {
		Machine x = t.machine(t.host(plugins, files), "hostfs", pnach);
		Thread *main = x.ee_threads.front().get();
		u32 lowest = ~0u;
		bool counting = false;
		x.before_step = [&](Thread &c) {
			if (&c != main) return;
			u32 sp = static_cast<u32>(c.r[29]);
			if (sp <= 0x1f00000 || sp >= 0x1fe0000) return;
			counting |= !x.calls.empty() && x.calls.back().name == "cvFsInit";
			if (counting) lowest = std::min(lowest, sp);
		};
		x.run();
		return 0x1fe0000 - lowest;
	};
	u32 before = depth("", {}), after = depth("hostfs.irx\nfilelog.irx\nhostfs.irx\n", t.early);
	t.expect("stacked hooks use almost none of the game thread's stack", after - before <= 600);
	say("     deepest use after start-up: {} bytes unhooked, {} with 3 plugins", before, after);

	bool all = true;
	for (auto want : { "host:IRX/SOUND.IRX", "cdrom0:/IRX/MISSING.IRX;1", "host:DATA/ROOT.BIN", "host:DATA/FIELD/A.BIN", "host:BTL/FIELD/A.BIN", "host:BTL/BATTLE/B.BIN",
	                   "BTL:NOPE.BIN", "host:DATA/SOUND/S.BIN", "CDV:data.cvm", "host:BGM/M.ADX", "host:ENV/E/X.ADX" })
		all &= std::ranges::any_of(N, [&](auto &c) { return c.args[0] == want; });
	t.expect("HostFS redirects", all, text(N));
	t.expect("callee-saved registers kept in cvFsOpen (128 bit)", std::ranges::count(N, GameCall{ "check", { "kept", "1" } }) == 1);
	if (t.reference) {
		Machine o = t.machine(t.host("", files), "hostfs", *t.reference, true);
		o.run();
		auto old = normal(o.calls), mine = N;
		for (auto *v : { &old, &mine }) for (auto &c : *v) if (c.name == "load_module") c.args.resize(1);
		t.expect("identical to original HostFS.pnach, call for call", old == mine, text(old) + "\n     instead of" + text(mine));
	}

	m = simulate("hostfs.irx\n", t.late);
	auto late = normal(m.calls), early = N;
	late.erase(late.begin(), late.begin() + 2);
	early.erase(early.begin(), early.begin() + 2);
	t.expect("late loader: same file redirects after CRI start-up", late == early, text(late));
	m = simulate("hostfs.irx\nfilelog.irx\ntemplate.irx\nee_payload.irx\n", t.early);
	t.expect("hostfs + filelog + template + ee_payload",
		normal(m.calls) == N && m.log.contains("heap at 00AACC80") && m.log.contains("handle"), m.log);
	m = simulate("", t.early);
	t.expect("without the plugin: game runs unmodified", normal(m.calls) == P);
	m = t.machine(t.host("hostfs.irx\n", files), "hostfs", t.early);
	m.run(60'000'000, reboot_after(6));
	m.run();
	t.expect("IOP reboot in the middle of file access", m.calls.size() > 20 && m.calls.back().args[0] == "VOL:A.BIN", text(m.calls));
}
}
