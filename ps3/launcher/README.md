# The PS3 launcher (prototype)

For all steps in order see [`ps3/README.md`](../README.md).

For PS3s with custom firmware and Cobra. The goal: the original disc image, mods in a folder on the PS3's hard drive as on a USB drive for a
PS2, and mods that can save. What is missing for that is a patch for the PS3's PS2 emulator, `ps2_netemu`. Until there is one, the launcher
only shows what is ready and mounts the disc image through webMAN. The first version ran on a real PS3 (firmware 4.91, Cobra 8.5, webMAN MOD
1.47.46), but couldn't mount: webMAN's `/mount.ps3` does nothing while a program runs, `/mount_ps3` does. That is fixed, and so far only tested
on a PC. Whether the right disc is mounted is asked from Cobra, not from webMAN.

| On the PS3 | |
|---|---|
| `/dev_hdd0/PS2ISO` | The disc image, with any name. With several, left and right choose |
| `/dev_hdd0/irxme/mods/p3fes` | The mods, the same folder as for a PS2 |
| `/dev_hdd0/irxme` | Also the backup of the emulator, once it was patched |

The emulator can only open files that exist, and can't make them longer. So the launcher makes `overlay.vfs` with its full size. A new
emulator is written next to the one in use, read again, and only then the two change names. Sony's emulator and keys are not part of this
project and must not be added to it.

| | |
|---|---|
| `core.hpp` | Finds game and mods, replaces the emulator. Runs on a PC too |
| `screens.hpp`, `look.hpp` | What the screens show, and how it is drawn |
| `main.cpp` | TV, controller, system folder, webMAN |
| `test.cpp` | Tests `core.hpp` on a PC, with a power cut after every write |
| `look/`, `overlay.inc` | Finished files. Photo and font are those of [`console/start/look`](../../console/start/look/README.md) |

## Building

From the repository's folder on Linux, with [ps3dev](https://github.com/ps3dev/ps3dev) (nightly-2026-12-28) unpacked, `PS3DEV` and `PSL1GHT`
set to its folder, and `$PS3DEV/bin` and `$PS3DEV/ppu/bin` in the `PATH`:

    g++ -std=c++23 -O2 -Iinclude -o test ps3/launcher/test.cpp && ./test

    mkdir -p build/ps3/USRDIR
    ppu-g++ -std=c++23 -O2 -mcpu=cell -mhard-float -I$PSL1GHT/ppu/include -Ips3/launcher -o build/launcher.elf ps3/launcher/main.cpp \
        -L$PSL1GHT/ppu/lib -lgcm_sys -lrsx -lsysutil -lio -lnet -lsysmodule -lm -lrt -llv2
    ppu-strip build/launcher.elf && sprxlinker build/launcher.elf
    make_self_npdrm build/launcher.elf build/ps3/USRDIR/EBOOT.BIN UP0001-IRXME0001_00-0000000000000000
    cp ps3/launcher/ICON0.PNG build/ps3/
    sfo --title "PS2-IRX-ME" --appid IRXME0001 -f $PS3DEV/bin/sfo.xml build/ps3/PARAM.SFO
    pkg --contentid UP0001-IRXME0001_00-0000000000000000 build/ps3/ irxme-ps3.pkg
    package_finalize irxme-ps3.pkg
