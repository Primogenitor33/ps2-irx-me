// The export table of irxme.irx. It has to be the very first thing in the
// module, so the build links this file first.
#include <irxme/library.hpp>

// Taking one out or moving it would make existing plugins call the wrong function.
#define NAME(name) #name " "
static_assert(__builtin_strncmp(IRXME_LIBRARY(NAME), "read write fill read_string patch_code alloc reserve free call call_simple hook "
	"hook_instruction hook_native unhook temporary_string on_frame dropped_events on_loaded find on_code_change on_message ", 198) == 0);

#define ENTRY(name) " .word irxme_" #name "\n"
asm(".text\n .globl irxme_exports\n .type irxme_exports, @object\n irxme_exports:\n"
    " .word 0x41c00000, 0\n .byte 1, 1, 0, 0\n .ascii \"irxme\\0\\0\\0\"\n"
    " .word _start, irxme_nothing, irxme_nothing, irxme_nothing\n" IRXME_LIBRARY(ENTRY)
    " .word 0\n .size irxme_exports, . - irxme_exports\n");
extern "C" void irxme_nothing() {}
