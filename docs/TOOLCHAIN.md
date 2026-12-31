# Set up the toolchain

A plugin is an **IRX**: a relocatable MIPS module for the PS2's I/O processor (IOP).
Building one takes the [ps2dev](https://github.com/ps2dev/ps2dev) toolchain:

| Part | Used for |
|---|---|
| `mipsel-none-elf-g++` | IOP code: the plugin itself |
| `srxfixup` | Turns the linked ELF into an IRX |
| PS2SDK | IOP headers and libraries |
| `mips64r5900el-ps2-elf-g++` | EE code: the core, and plugins with an `ee` folder |

You also need a C++23 compiler for your own computer, to compile the build tool: g++ 13 or newer.
Tested with ps2dev's GCC 15.2.0 and Binutils 2.45.1 on Ubuntu 24.04. `irxme release` also uses `zip`.

## Linux, prebuilt (recommended)

About 275 MB to download. These commands are for Ubuntu 24.04 or newer. Other
distributions need the same libraries (GMP, MPFR, MPC) under their own names.

```bash
sudo apt install g++ zip curl libgmp10 libmpfr6 libmpc3

export PS2DEV=$HOME/ps2dev
mkdir -p "$PS2DEV"
curl -fL https://github.com/ps2dev/ps2dev/releases/download/latest/ps2dev-ubuntu-latest.tar.gz \
  | tar xz --strip-components 1 -C "$PS2DEV"
```

Add this to `~/.bashrc`, then open a new terminal:

```bash
export PS2DEV=$HOME/ps2dev
export PS2SDK=$PS2DEV/ps2sdk
export PATH=$PATH:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2SDK/bin
```

`PS2DEV` must be an absolute path without spaces.

## Windows

Use **WSL** and follow the Linux steps in it:

```powershell
wsl --install -d Ubuntu-24.04
```

Your drives are under `/mnt`, so a finished plugin can be copied straight to the game:

```bash
cp mymod.irx "/mnt/d/Games/PS2/irxme/p3fes/"
```

ps2dev also publishes a native build, `ps2dev-windows-latest.tar.gz`, made with MSYS2.
It has not been tried with this project.

## macOS

Not tried with this project. The prebuilt archive is `ps2dev-macos-latest.tar.gz`;
otherwise the steps are the same, with `brew install gcc gmp mpfr libmpc`.
If macOS refuses to run the tools, clear the quarantine flag:

```bash
xattr -dr com.apple.quarantine "$PS2DEV"
```

## Docker

ps2dev publishes the image `ps2dev/ps2dev:latest`. It is a small Alpine image, so
a compiler may have to be added. Not tried with this project.

```bash
docker run --rm -it -v "$PWD":/src -w /src ps2dev/ps2dev:latest sh
apk add g++ zip
```

## From source

Only needed if there is no prebuilt archive for your system, or to pin a version.
It compiles several GCC stages, so expect it to take a long time. On Ubuntu:

```bash
sudo apt install gcc g++ make cmake patch git texinfo flex bison gettext autopoint \
  libgsl-dev libgmp3-dev libmpfr-dev libmpc-dev zlib1g-dev
export PS2DEV=$HOME/ps2dev PS2SDK=$HOME/ps2dev/ps2sdk
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2DEV/dvp/bin:$PS2SDK/bin
git clone https://github.com/ps2dev/ps2dev.git
cd ps2dev
./build-all.sh
```

The steps come from ps2dev's README, which also lists packages for other
distributions. Check there first if something fails.

## Check it

```bash
mipsel-none-elf-g++ --version
mips64r5900el-ps2-elf-g++ --version
command -v srxfixup

git clone <this repository> ps2-irx-me && cd ps2-irx-me
g++ -std=c++23 -O2 -Iinclude -Igames -o irxme tools/*.cpp games/games.cpp
./irxme build   # everything into dist/
./irxme test    # runs it in the co-simulator, ends with "all passed"
```

You compile `irxme` by hand only once. It rebuilds itself when its own source changes.

## Problems

| Message | Fix |
|---|---|
| `unrecognized command-line option '-std=c++23'`, `print: No such file` or similar | g++ is older than 13 |
| `Set PS2DEV and PS2SDK first` | The exports are missing in this terminal |
| `mipsel-none-elf-g++: not found` | `$PS2DEV/iop/bin` is not in `PATH`. Older toolchains call it `mipsel-ps2-irx-gcc` or `iop-gcc`; update to a current one |
| `libmpc.so.3: cannot open shared object file` | Install the GMP, MPFR and MPC libraries |
| `GLIBC_2.xx not found` | The archive was built on a newer system than yours. Upgrade, use Docker, or build from source |
| `ABI is incompatible with that of the selected emulation` | EE code was built by hand. Let `irxme` do it. See [Plugin guide](PLUGIN_GUIDE.md#ee-code) |

The `latest` archives change over time. If a new one breaks the build, note the output
of the three commands above in your bug report.

## The small compiler

[`compiler/`](../compiler) has what compiling plugins needs, ready to run on 64-bit Windows and Linux, for programs such as mod
managers. It uses the headers of this repository, so those are always up to date. Its two `irxme` programs are not: after a
change to the build tool, run

```bash
./irxme compiler
```

and commit `compiler/`. `irxme release` and the build on GitHub stop if that was forgotten. It has to run on Linux or WSL, with Ubuntu's
`g++-mingw-w64-x86-64-posix` for the Windows program.

The PS2 compiler in it only has to be replaced when ps2dev has a new one that is needed: every version stays in the repository's
history, with about 90 MB.

```bash
./irxme compiler --linux --windows PS2DEV --dlls FOLDER/mingw32
```

- `--linux` takes the one from `$PS2DEV`.
- `--windows` takes `ps2dev-windows-latest.tar.gz` from [ps2dev](https://github.com/ps2dev/ps2dev/releases), unpacked.
- `--dlls` takes the DLLs which that one lacks, from [MSYS2's mingw32 packages](https://repo.msys2.org/mingw/mingw32/), unpacked into one folder:
  `gmp`, `isl`, `libgcc`, `libiconv`, `libwinpthread`, `mpc`, `mpfr`, `zstd`.

Both must have the same GCC version, then they make the same plugins, byte for byte. Update the versions and links in
`compiler/README.md` too, and the texts in `compiler/licenses`.
