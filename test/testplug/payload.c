#include <irxme_ee.h>
IRXME_ORIG(int, orig, int);
IRXME_EXPORT int native(int x) { return orig(x + 40) ? 0x7777 : 0; }
