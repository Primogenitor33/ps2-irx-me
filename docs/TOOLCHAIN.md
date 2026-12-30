# Set up the toolchain

A plugin is an **IRX**: a relocatable MIPS module for the PS2's I/O processor (IOP).
Building one takes the [ps2dev](https://github.com/ps2dev/ps2dev) toolchain:

| Part | Used for |
|---|---|
| `mipsel-none-elf-gcc` | IOP code: the plugin itself |
| `srxfixup` | Turns the linked ELF into an IRX |
| PS2SDK | IOP headers and build rules (`Makefile.iopglobal`) |
| `mips64r5900el-ps2-elf-gcc` | EE code: the core, and plugins with an EE payload |

You also need GNU make and Python 3.11 or newer. Tested with GCC 15.2.0, Binutils 2.45.1 and
Python 3.13 on Ubuntu 24.04.

## Linux, prebuilt (recommended)

About 275 MB to download. These commands are for Ubuntu 24.04 or newer. Other
distributions need the same libraries (GMP, MPFR, MPC) under their own names.

```bash
sudo apt install make python3 curl libgmp10 libmpfr6 libmpc3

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
otherwise the steps are the same, with `brew install make python gmp mpfr libmpc`.
If macOS refuses to run the tools, clear the quarantine flag:

```bash
xattr -dr com.apple.quarantine "$PS2DEV"
```

## Docker

ps2dev publishes the image `ps2dev/ps2dev:latest`. It is a small Alpine image, so
make, bash and Python may have to be added. Not tried with this project.

```bash
docker run --rm -it -v "$PWD":/src -w /src ps2dev/ps2dev:latest sh
apk add make bash python3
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
mipsel-none-elf-gcc --version
mips64r5900el-ps2-elf-gcc --version
command -v srxfixup

git clone <this repository> ps2-irx-me && cd ps2-irx-me
make            # everything for Persona 3 FES into dist/p3fes/
make test       # runs it in the co-simulator, ends with "p3fes: all passed"
```

## Problems

| Message | Fix |
|---|---|
| `No module named 'tomllib'` | Python is older than 3.11 |
| `Set PS2DEV and PS2SDK first` | The exports are missing in this terminal |
| `mipsel-none-elf-gcc: command not found` | `$PS2DEV/iop/bin` is not in `PATH`. Older toolchains call it `mipsel-ps2-irx-gcc` or `iop-gcc`; update to a current one |
| `libmpc.so.3: cannot open shared object file` | Install the GMP, MPFR and MPC libraries |
| `GLIBC_2.xx not found` | The archive was built on a newer system than yours. Upgrade, use Docker, or build from source |
| `ABI is incompatible with that of the selected emulation` | EE code was built by hand without the flags in `mk/plugin.mk`. See [Plugin guide](PLUGIN_GUIDE.md#ee-payloads) |

The `latest` archives change over time. If a new one breaks the build, note the output
of the three commands above in your bug report.
