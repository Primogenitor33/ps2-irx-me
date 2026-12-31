// Known addresses in Ratchet & Clank (U) SCUS-97199, ELF CRC CE4933D0.
//
// Only what is below 0015EF00 is always there and always in the same place. Code
// of a level is somewhere else in every level: use on_code_change() and find().
#pragma once

namespace rac1 {
using address = unsigned int;
constexpr address main                      = 0x0012D9D8;  // runs a level, unpacks the next one, forever
constexpr address unpack_level              = 0x0012D8F8;  // () -> the new level's main()
constexpr address FlushCache                = 0x00118A80;  // (what)
constexpr address sceSifCallRpc             = 0x0011B1C8;
constexpr address sceSifAllocIopHeap        = 0x0011C8C8;  // (size)
constexpr address sceSifFreeIopHeap         = 0x0011C9B0;  // (iop address)
constexpr address _sceSifLoadModuleBuffer   = 0x0011CB70;  // (iop address, arglen, args, int *result)
constexpr address sceSifLoadModuleBuffer    = 0x0011CD78;  // (iop address, arglen, args)

constexpr address sceCdRead                 = 0x00121450;  // (sector, count, buffer, mode)
constexpr address sceCdSync                 = 0x00120C30;  // (mode)
constexpr address sceCdGetError             = 0x00121630;
constexpr address snd_StreamSafeCdRead      = 0x0012ED58;  // the same, through the sound driver while it streams; name is a guess
constexpr address snd_streaming             = 0x0015EC8C;  // int, reads go through the sound driver
constexpr address snd_read_pending          = 0x0015EC94;  // int, set: the game's callback runs once the read is over
constexpr address snd_read_status           = 0x00137B00;  // int, 1 while reading, 0 when done; the error is at +16
constexpr address read_sectors              = 0x0012F208;  // (sector, count, buffer), waits
constexpr address read_contents             = 0x0012F2B8;  // disc's table of contents, sector 1500
constexpr address read_level_contents       = 0x0012F368;  // (level)
constexpr address contents                  = 0x00137B80;  // {sector, size} pairs and lists of sectors
constexpr address level_contents            = 0x0013A4E0;

constexpr address title_main                = 0x001E9658;  // the title screen's main(), only while it is loaded

constexpr address bolts                     = 0x0015ED98;  // int, as shown on screen
constexpr address level                     = 0x0015ED84;  // int, 0 Veldin, 1 Novalis, 5 Rilgar
constexpr address bolts_collected           = 0x0013DF38;  // int[19], one per level, rises together with bolts
}
