// Known addresses in Persona 3 FES (U) SLUS-21621, ELF CRC 94A82AAA.
// Most come out of TGE's HostFS patch. The comment says how each name was
// obtained:
//   [str] named by a debug string in the patch
//   [use] deduced from how the patch calls or hooks it
//   [elf] confirmed in the game executable
//   [?]   in the patch's symbol table, but its purpose is a guess/unknown
#pragma once

namespace p3f {
using address = unsigned int;
constexpr address main                    = 0x00193980;  // [use] patch's own entry point
constexpr address heap_start              = 0x0077F494;  // [str] "executable memory size"

constexpr address printf                  = 0x00541760;  // [use] (fmt, ...)
constexpr address sprintf                 = 0x00508670;  // [?]   (dst, fmt, ...) by prototype
constexpr address sceSifLoadModule        = 0x0050C4E8;  // [elf] (path, arglen, args): call this one
constexpr address _sceSifLoadModule       = 0x0050C2C0;  // [elf] internal (path, arglen, args, int *result, mode): hook this one
constexpr address unk_0050CA18            = 0x0050CA18;  // [?]

constexpr address fsSetDir                = 0x00101520;  // [str] ("DEV:dir")
constexpr address cvFsInit                = 0x00547668;  // [use] CRI file system start-up
constexpr address cvFsAddDev              = 0x00555B10;  // [use] ("HOST", interface, 0)
constexpr address cvFsOpen                = 0x00556048;  // [use] (name, dirlist, mode)
constexpr address cvFsByName_005566D0     = 0x005566D0;  // [use] (name) likely GetFileSize
constexpr address cvFsByName_00556790     = 0x00556790;  // [use] (name, dirlist?)
constexpr address cvFsByName_00556BE8     = 0x00556BE8;  // [use] (name)
constexpr address cvFsByName_00557050     = 0x00557050;  // [use] (name)
constexpr address unk_00556B28            = 0x00556B28;  // [?]   hooked, passed through
constexpr address unk_00556ED0            = 0x00556ED0;  // [?]   hooked, passed through
constexpr address unk_00556F90            = 0x00556F90;  // [?]   hooked, passed through
constexpr address hostGetInterface        = 0x0055B760;  // [use] device interface for "HOST"
constexpr address hostFileExists          = 0x0055BA68;  // [use] (path) -> bool
constexpr address unk_001DADA8            = 0x001DADA8;  // [?]
constexpr address unk_0055B700            = 0x0055B700;  // [?]
constexpr address unk_0055D108            = 0x0055D108;  // [?]
constexpr address unk_00566B08            = 0x00566B08;  // [?]   patch hooks it with a no-op
constexpr address unk_00569058            = 0x00569058;  // [?]
constexpr address memory_card_text        = 0x006B3860;  // [elf] "Checking memory card (8MB)", 32 bytes, then 32 for the second line
constexpr address dirlist_SOUND           = 0x00638320;  // [use] cvFsOpen dirlist for /SOUND
}
