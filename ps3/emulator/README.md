# Mods from a folder, in the PS3's PS2 emulator (prototype)

Code for `ps2_netemu`, build 17495 with Cobra's patch. The game's disc image stays as it is. `disc.map` says which sectors of the disc come
from another file, and our code reads those from the mods folder on the PS3's hard drive. For the game it is the same disc that
`irxme disc build` makes. It hasn't run on a PS3 yet, and mods can't save with it. Sony's emulator is not part of this project: you need your
own, decrypted, and have to encrypt the result again. [`ps3/README.md`](../README.md) has all steps in order.

    irxme disc map p3fes game.iso MODS disc.map

| On the PS3 | |
|---|---|
| `/dev_hdd0/irxme/disc.map` | Make it again after each change of the mods |
| `/dev_hdd0/irxme/mods/p3fes` | The same files as in `MODS` |

Another game, or a list that doesn't fit, changes nothing: the first sector of the disc's own description has to be the same.

| | |
|---|---|
| `map.hpp` | What is in `disc.map` |
| `disc.hpp` | Reads the disc with the files in it. Runs on a PC too |
| `payload.cpp` | The way from the emulator to `disc.hpp` and back |
| `patch.hpp`, `patch.cpp` | Puts the code into the emulator, after checking every place |
| `test.cpp` | Tests `disc.hpp` on a PC |

## Building

From the repository's folder, with the toolkit as for the [launcher](../launcher/README.md):

    mkdir -p build
    g++ -std=c++23 -O2 -o build/test-disc ps3/emulator/test.cpp && build/test-disc
    ppu-g++ -std=c++23 -O2 -mcpu=cell -msoft-float -mno-altivec -ffreestanding -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables \
        -fno-stack-protector -fno-tree-loop-distribute-patterns -fno-builtin -nostdlib -Wl,-Ttext=0x47D0 -Wl,-e,0x47D0 -o build/payload.elf ps3/emulator/payload.cpp
    ppu-objcopy -O binary -j .text build/payload.elf build/payload.bin
    g++ -std=c++23 -O2 -o build/patch ps3/emulator/patch.cpp
    build/patch ps2_netemu.elf build/payload.bin ps2_netemu.irxme.elf
