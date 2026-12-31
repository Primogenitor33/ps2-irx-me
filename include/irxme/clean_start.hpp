// For our modules that start together with the IOP.
#pragma once
extern "C" {
#include <loadcore.h>
#include <stdio.h>
extern unsigned int irxme_variables[], irxme_variables_end[];
}

namespace irxme {
// Has to come first in _start(). The system's loader sets a module's variables to zero, but on a console that seems not to be
// certain, and it doesn't empty the data cache before it starts the module. So do both again, and say if it was needed.
inline void clean_start(const char *name)
{
	auto direct = [](unsigned int *p) { return reinterpret_cast<volatile unsigned int *>(reinterpret_cast<unsigned int>(p) | 0xA0000000); };
	int in_cache = 0, in_memory = 0;
	for (unsigned int *p = irxme_variables; p < irxme_variables_end; p++) {
		if (*direct(p)) in_memory++;
		else if (*const_cast<volatile unsigned int *>(p)) in_cache++;
	}
	FlushDcache();
	for (unsigned int *p = irxme_variables; p < irxme_variables_end; p++) *direct(p) = 0;
	if (in_cache || in_memory) printf("[%s] cleared leftovers: %d in the cache, %d in memory\n", name, in_cache, in_memory);
}
}
