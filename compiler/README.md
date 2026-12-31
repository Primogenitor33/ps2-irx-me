# Small compiler

Compiles plugins into `.irx` and `.ram` files, for mod managers and other programs. Nothing to install, no settings. It uses the
headers and game descriptions of this repository, so it has to stay in it.

| | For |
|---|---|
| `windows/irxme.exe` | 64-bit Windows |
| `linux/irxme` | 64-bit Linux and WSL |

```
compiler\windows\irxme.exe plugin FOLDER --game p3fes --out OUT
compiler/linux/irxme plugin FOLDER --game p3fes --out OUT
```

- `FOLDER` has the plugin's source and its name. Games: `p3fes`, `rac1`.
- The last line printed is the finished file. Lines with `warning:` before it are worth showing.
- If it fails, the exit code isn't 0 and the compiler's messages are printed.
- On Windows, the paths may only have letters that the Windows language knows.

As a submodule, without the older versions:

```bash
git submodule add --depth 1 https://github.com/Primogenitor33/ps2-irx-me
```

How it is updated: [Toolchain](../docs/TOOLCHAIN.md#the-small-compiler).

## Licences and source

PS2-IRX-ME is under the MIT licence. The compiler in it is a part of [ps2dev](https://github.com/ps2dev/ps2dev), with unchanged
programs. The licences apply to these programs, not to the plugins they compile. [LICENSE](LICENSE) lists which
one applies to what. Texts are in `licenses` and `windows/licenses`.

| Part | Licence | Source |
|---|---|---|
| GCC 15.2.0 | GPL 3, with the runtime exception | `ee`: [ps2dev/gcc, ee-v15.2.0](https://github.com/ps2dev/gcc/tree/ee-v15.2.0). `iop`: [GNU's 15.2.0](https://ftp.gnu.org/gnu/gcc/gcc-15.2.0/) |
| Binutils 2.45.1 | GPL 3 | `ee`: [ps2dev/binutils-gdb, ee-v2.45.1](https://github.com/ps2dev/binutils-gdb/tree/ee-v2.45.1). `iop`: [GNU's 2.45.1](https://ftp.gnu.org/gnu/binutils/) |
| Newlib: headers in `ee` | BSD and similar, in the headers | [ps2dev/newlib, ee-v4.6.0](https://github.com/ps2dev/newlib/tree/ee-v4.6.0) |
| PS2SDK: headers, `iopfixup` | AFL 2.0 | [ps2dev/ps2sdk](https://github.com/ps2dev/ps2sdk) |
| GMP, MPFR, MPC in `linux` | LGPL 3 | [Ubuntu 24.04's packages](https://packages.ubuntu.com/source/noble/) `gmp`, `mpfr4`, `mpclib3` |
| The DLLs in `windows/lib` | see `windows/licenses`; GMP, MPFR, MPC: LGPL 3; isl: MIT | [MSYS2's source packages](https://repo.msys2.org/mingw/sources/) |
