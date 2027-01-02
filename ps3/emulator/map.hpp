// disc.map: which sectors of the disc come from somewhere else than the disc image. The tool or the launcher writes it, our code in the
// PS3's PS2 emulator reads it. Numbers are big-endian, as the PS3 has them.
#pragma once
#include <cstdint>

namespace discmap {
using u8 = std::uint8_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
constexpr u32 SECTOR = 2048, VERSION = 1, PAGE = 4096, MOST_PAGES = 1024;
constexpr u64 MAGIC = 0x4952584D454D4150;                  // "IRXMEMAP"
constexpr char MAP[] = "irxme/disc.map";                  // on the PS3's hard drive, without /dev_hdd0/

/* Sector 0. Sector 1 is a copy of sector 16 of the disc image: only the disc this was made for gets the mods. */
struct Header {
	u64 magic;
	u32 version, sectors;                                    // of the whole disc with the mods
	u64 image;                                               // size of the disc image in bytes
	u32 ranges, ranges_at, paths_at;                         // how many, and where in this file in bytes. ranges_at at a multiple of PAGE
	u32 save, save_path;                                     // the first sector of save.hpp, 0: mods can't save. And its file, from paths_at
	u32 usb_path;                                            // the same file on a USB drive, 0: mods save on the PS3. See usb.hpp
};
/* In order of their sectors, none overlaps another. What is left of the last sector is zeros. */
struct Range {
	u32 sector, bytes;
	u32 path;                                                // from paths_at, 0: in this file
	u32 from;                                                // the sector there
};
static_assert(sizeof(Header) == 48 && sizeof(Range) == 16);
}
