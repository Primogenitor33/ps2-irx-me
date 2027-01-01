#include <irxme_ee.hpp>
IRXME_EXPORT int meeting = 5;
IRXME_SHARED(u32, other);
IRXME_EXPORT int ask() { return other ? *reinterpret_cast<volatile int *>(other) : -1; }
