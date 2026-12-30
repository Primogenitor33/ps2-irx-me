#include <irxme_ee.h>
#include <irxme_game.h>
#define X(n,a,i) IRXME_FN(int, n, a, ...);
#include "common_fns.h"
#include "fns.h"
#undef X
#define IRXME_FN_AT(r, n, a, ...) IRXME_FN(r, n, a, __VA_ARGS__)
IRXME_FN_AT(int, sceSifLoadModule, IRXME_LOAD_MODULE, const char *, int, const char *);
IRXME_FN(int, kept_, kept, u32, ...);
#define kept(f, ...) kept_(f, __VA_ARGS__)
#define V(n) (*(volatile int *)(0x300000 + 4 * (n)))
