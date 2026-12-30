// What a test program can call. Compiled like an EE payload.
#pragma once
#include <irxme_ee.hpp>
#include "stand_ins.hpp"
#define IRXME_STAND_INS_(id) <id/test/stand_ins.hpp>
#define IRXME_STAND_INS(id) IRXME_STAND_INS_(id)
#include IRXME_STAND_INS(IRXME_GAME)
using irxme::game;
#define DECLARE(name, address, id) IRXME_FUNCTION(int, name, address, ...);
COMMON_STAND_INS(DECLARE)
GAME_STAND_INS(DECLARE)
IRXME_FUNCTION(int, kept_thunk, kept, u32, ...);
template <class... A> int kept(u32 function, A... args) { return kept_thunk(function, args...); }

extern "C" int load_module(const char *path, int arglen, const char *args);
IRXME_THUNK_(load_module, " la $25, load_module_address\n");
asm(".globl load_module_address\n load_module_address = %0\n" :: "i"(irxme::game.load_module ? irxme::game.load_module : irxme::game.trigger));

#define V(n) (*reinterpret_cast<volatile int *>(0x300000 + 4 * (n)))
