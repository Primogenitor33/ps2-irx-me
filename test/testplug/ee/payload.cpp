#include <irxme_ee.hpp>
IRXME_ORIGINAL(int, original, int);
IRXME_EXPORT int native(int x) { return original(x + 40) ? 0x7777 : 0; }
IRXME_SHARED(u32, target);
IRXME_REPLACE(00300100, volatile u32 *, &target);      /* a word of the "game" that points here */
IRXME_CODE(".globl counter_code\n counter_code: lui $2, %hi(target)\n jr $31\n lw $2, %lo(target)($2)");
IRXME_PATCH(00300110, "j counter_code\n nop");
