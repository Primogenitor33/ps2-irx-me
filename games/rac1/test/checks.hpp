// The loader has to work without a function that loads modules by path.
#pragma once
#include "../../../tools/tests.hpp"

namespace games::rac1 {
inline void checks(Tests &t)
{
	Machine m = t.machine(t.host("template.irx\n"), "basic", t.early);
	m.run();
	t.expect("core loaded through LOADFILE's own request", !m.calls.empty() && m.calls[0].args[0] == "host:irxme/rac1/irxme.irx");
}
}
