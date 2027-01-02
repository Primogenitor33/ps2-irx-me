# The PS3 launcher (prototype)

For all steps in order see [`ps3/README.md`](../README.md).

For PS3s with custom firmware and Cobra. The goal: the original disc image, mods in a folder on the PS3's hard drive as on a USB drive for a
PS2, and mods that can save. That needs a patch inside the PS3's PS2 emulator, `ps2_netemu`, which runs in its own lpar, so the launcher makes
it on the console itself: it decrypts the console's own emulator, puts our code in, and signs it again, keeping a backup first. The LV2 key for
that is the player's own - they put a scetool keyfile on a USB drive the first time, and the launcher keeps only the one key it needs for later
updates. Nothing of Sony's is shipped. This whole path is tested on a PC, not yet on a real PS3. The first version ran on a real PS3 (firmware
4.91, Cobra 8.5, webMAN MOD 1.47.46); webMAN's `/mount.ps3` does nothing while a program runs, `/mount_ps3` does, and whether the right disc is
mounted is asked from Cobra, not webMAN.

| On the PS3 | |
|---|---|
| `/dev_hdd0/PS2ISO` | The disc image, with any name. With several, left and right choose |
| `/dev_hdd0/irxme/mods/p3fes` | The mods, the same folder as for a PS2 |
| `/dev_usbNNN/irxme/keys` | A scetool keyfile, read once to patch the emulator |
| `/dev_usbNNN/irxme/saves/p3fes/overlay.vfs` | What mods saved, if "Mod saves" is set to the USB drive |
| `/dev_hdd0/irxme` | The kept LV2 key, the backup of the emulator once it was patched, `disc.map`, and the settings |

`disc.map` tells the patch where the mods are. The launcher makes it before the game starts, and again only when the disc image, the launcher, or
the name or size of a mod's file changed.

Up and down choose where mods save: on the PS3 or on a USB drive (FAT32). Each has its own saves. With the USB drive, the patched emulator
writes to it while the game runs, so leave it in. A new drive begins with the saves on the PS3. If the drive is missing or taken out, mods get an
error when they save, and nothing is saved on the PS3 instead.

The emulator can only open files that exist, and can't make them longer. So the launcher makes `overlay.vfs` with its full size. A new
emulator is written next to the one in use, read again, and only then the two change names. Sony's emulator and keys are not part of this
project and must not be added to it.

| | |
|---|---|
| `core.hpp` | Finds game and mods, replaces the emulator. Runs on a PC too |
| `prepare.hpp` | Makes `disc.map`, with [`layout.hpp`](../emulator/layout.hpp) |
| `saves.hpp` | Mod saves on a USB drive |
| `screens.hpp`, `look.hpp` | What the screens show, and how it is drawn |
| `main.cpp` | TV, controller, system folder, webMAN |
| `test.cpp` | Tests all of that on a PC, with a power cut after every write |
| `look/`, `overlay.inc` | Finished files. Photo and font are those of [`console/start/look`](../../console/start/look/README.md) |

## Building

GitHub builds the package for every push, see the `ps3` runs under [Actions](https://github.com/Primogenitor33/ps2-irx-me/actions/workflows/ps3.yml):
open the newest one and download `ps2-irx-me-ps3` at the bottom (needs a GitHub account). By hand:

From the repository's folder on Linux, with [ps3dev](https://github.com/ps3dev/ps3dev) (nightly-2026-12-28) unpacked, `PS3DEV` and `PSL1GHT`
set to its folder, and `$PS3DEV/bin` and `$PS3DEV/ppu/bin` in the `PATH`:

    g++ -std=c++23 -O2 -Iinclude -o test ps3/launcher/test.cpp && ./test

    ./irxme build p3fes && ./irxme disc kit p3fes build/p3fes.kit      # our parts of the disc, in the launcher
    mkdir -p build/ps3/USRDIR
    # our code for the emulator, which the launcher embeds and installs (see ps3/emulator/README.md)
    ppu-g++ -std=c++23 -O2 -mcpu=cell -msoft-float -mno-altivec -ffreestanding -fno-exceptions -fno-rtti \
        -fno-asynchronous-unwind-tables -fno-stack-protector -fno-tree-loop-distribute-patterns -fno-builtin -nostdlib \
        -Wl,-Ttext=0x47D0 -Wl,-e,0x47D0 -o build/payload.elf ps3/emulator/payload.cpp
    ppu-objcopy -O binary -j .text build/payload.elf build/payload.bin
    ppu-g++ -std=c++23 -O2 -mcpu=cell -mhard-float -I$PSL1GHT/ppu/include -I$PS3DEV/portlibs/ppu/include -Ips3/launcher \
        -o build/launcher.elf ps3/launcher/main.cpp \
        -L$PSL1GHT/ppu/lib -L$PS3DEV/portlibs/ppu/lib -lgcm_sys -lrsx -lsysutil -lio -lnet -lsysmodule -lm -lrt -llv2 -lz
    ppu-strip build/launcher.elf && sprxlinker build/launcher.elf
    make_self_npdrm build/launcher.elf build/ps3/USRDIR/EBOOT.BIN UP0001-IRXME0001_00-0000000000000000
    cp ps3/launcher/ICON0.PNG build/ps3/
    sfo --title "PS2-IRX-ME" --appid IRXME0001 -f $PS3DEV/bin/sfo.xml build/ps3/PARAM.SFO
    pkg --contentid UP0001-IRXME0001_00-0000000000000000 build/ps3/ irxme-ps3.pkg
    package_finalize irxme-ps3.pkg
