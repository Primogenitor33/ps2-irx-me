# Mods from a folder, in the PS3's PS2 emulator (prototype)

Code for `ps2_netemu`, build 17495 with Cobra's patch. The game's disc image stays as it is. `disc.map` says which sectors of the disc come
from another file, and our code reads those from the mods folder on the PS3's hard drive. For the game it is the same disc that
`irxme disc build` makes. It runs on a real PS3, mods save there
on the hard drive and on USB. Sony's emulator is not part of this project: you need your
own, decrypted, and have to encrypt the result again. [`ps3/README.md`](../README.md) has all steps in order.

The launcher makes `disc.map` by itself. For tests, the tool makes the same one:

    irxme disc map p3fes game.iso MODS disc.map

| On the PS3 | |
|---|---|
| `/dev_hdd0/irxme/disc.map` | |
| `/dev_hdd0/irxme/mods/p3fes` | The same files as in `MODS` |

Another game, or a list that doesn't fit, changes nothing: the first sector of the disc's own description has to be the same.

| | |
|---|---|
| `map.hpp` | What is in `disc.map` |
| `layout.hpp` | Decides where everything goes and makes `disc.map`, for the tool and the launcher |
| `disc.hpp` | Reads the disc with the files in it. Runs on a PC too |
| `save.hpp` | How mods save, both sides of it |
| `usb.hpp` | Saves on a USB drive: the drive's commands, and finding the file on FAT32 or FAT16 |
| `payload.cpp` | The way from the emulator to `disc.hpp` and back |
| `patch.hpp`, `patch.cpp` | Puts the code into the emulator, after checking every place |
| `test.cpp` | Tests `disc.hpp` on a PC |

### Saving

The game can only read its disc. So there are 24,576 more sectors behind the real ones, and reading one of them by itself is a command:
`discfs.irx` collects up to 2 KB in the game's memory and one command says where, the patch takes them from there, writes what has changed
into `overlay.vfs` and compares it. The sectors take no space on the hard drive. A small settings file takes 6 commands, 20,000 bytes 16.

The PS3 runs the PS2's driver processor (IOP) on an SPU, which writes its memory back late: a cache of 64 KB, 4 lines of 128 bytes in each of
128 sets, the oldest goes first. So `discfs.irx` reads eight other lines of each set first. The emulator's own code finds that memory at
0x400000000, its own way to write everything back is at 0x11E898. There is a sum over each block. If the patch never sees the right bytes, the
first way is used: two bytes with each command, 74 for the small file and 16,844 for the large one. That was all there was in the first
version, it worked on a real PS3 and was very slow. The new way hasn't run on a PS3 yet.

This works because the emulator hands each read of the game on as it is, one at a time, without reading ahead (0x133D64). Its function for
writing is at 0x1ED458, with the same four parameters as the one for reading at 0x1ED5CC (file, position, memory, size). It can't make a file
longer or fill holes in one. Both were found by reading the code.

### Saving on a USB drive

Sony's emulator has no driver for USB drives, but it does have Sony's library for USB drivers (cellUsbd), which it uses for controllers and
Bluetooth. The patch adds a driver there. It never changes the drive's file system: the launcher has made `overlay.vfs` in its full size, and the patch
looks up where its sectors are and writes only those. Before the first write it compares both headers with the copy that the launcher made on the
PS3, so another drive is left alone. Each sector goes to the drive first, then to that copy, from which the game reads.

| Function | Address |
| --- | --- |
| Add a driver | 0x84F74 (name, probe, attach, detach) |
| Find a descriptor | 0x855A8 (device, after, type) |
| Open a pipe | 0x85618 (device, endpoint) |
| Control and bulk transfer | 0x85538 (pipe, setup, memory, callback, argument), 0x854E0 (pipe, memory, size, callback, argument) |

The disc's task (0x12C110) and the USB task (0xBA284) are both run by the emulator's scheduler on the first hardware thread, so they never run at
the same time. The patch waits like the emulator does for its hard drive, with timer 12 and signal 0x40000000, and the USB task runs meanwhile. All of
this was found by reading the code. On a PC, the FAT code is tested with a simulated drive, and was compared with Linux's.

## Building

From the repository's folder, with the toolkit as for the [launcher](../launcher/README.md):

    mkdir -p build
    g++ -std=c++23 -O2 -o build/test-disc ps3/emulator/test.cpp && build/test-disc
    ppu-g++ -std=c++23 -O2 -mcpu=cell -msoft-float -mno-altivec -ffreestanding -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables \
        -fno-stack-protector -fno-tree-loop-distribute-patterns -fno-builtin -nostdlib -Wl,-Ttext=0x47D0 -Wl,-e,0x47D0 -o build/payload.elf ps3/emulator/payload.cpp
    ppu-objcopy -O binary -j .text build/payload.elf build/payload.bin
    g++ -std=c++23 -O2 -o build/patch ps3/emulator/patch.cpp
    build/patch ps2_netemu.elf build/payload.bin ps2_netemu.irxme.elf
