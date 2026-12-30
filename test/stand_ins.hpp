// Functions the general tests hook and call, at addresses no real game uses
// for something the tests need: name, address, id.
#pragma once
#define COMMON_STAND_INS(X) \
	X(check, 0x00330000, 1) \
	X(ta, 0x00330100, 2) \
	X(tb, 0x00330200, 3) \
	X(tc, 0x00330300, 4) \
	X(inner, 0x00330400, 5)
