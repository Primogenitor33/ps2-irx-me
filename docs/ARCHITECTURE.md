# How it works

```
pnach      main() ─► loader ─► first module load ─► host:irxme/<id>/irxme.irx
IOP        irxme.irx  uploads the EE agent, exports library "irxme", loads plugins.txt
EE         agent       memory access, calls, hooks, on behalf of the IOP
IOP        plugins     your code
```

On a real console there is no pnach and no `host:`. [How that works](HARDWARE.md#how-it-works).

## Per game, and not

`games/<id>/game.hpp` holds everything the shared code needs to know about a game, as a `constexpr`
object. The loader, core, plugins and build tool all use that same object. The core contains EE code linked at a fixed address, so **there is one
core per game**. Nothing outside `games/` may contain a game address; `games/_synthetic` exists to
catch that.

Mixing up games would write into the wrong memory, so three things prevent it: each game has a
folder of its own, the loader tells the core which game it is and the core refuses a mismatch,
and plugins carry a tag that the core checks before loading them.

## Loader

The pnach diverts the game's entry function, normally `main()`. The stub saves the first two
instructions of the *trigger*, normally the game's internal module loader, and puts a jump there.
When the game loads its first module, the stub restores them, loads `irxme.irx`, runs the
agent it uploaded, and lets the game continue. By then the game has already reset the IOP, so the
modules survive.

If anything fails, the game runs unmodified.

## Memory

The pnach makes the game leave a range alone, usually by raising the start of its heap:

| Offset | |
|---|---|
| `0` | Loader, 768 bytes |
| `0x300` | Agent, the first hooks, its stack: 68 KB |
| `0x11300` | Plugins (`alloc`, `reserve`), up to the end |

If the range lies below `00100000`, the first two are at its top instead: the lower part belongs to Neutrino
until the game has reset the IOP.

In Persona 3 FES the range is `009ACD00`-`00AACC80`, as in the original HostFS pnach.

## Mailbox

The two processors talk through a structure in IOP RAM (`include/irxme/protocol.hpp`), which the EE
can reach directly in kernel mode. The game's SIF RPC and command channels are not used.
Channel 0 belongs to the agent thread, channels 1 to 4 to hooks.

- **Hook**: the EE copies the registers into a channel, posts an event, and serves requests
  until the IOP reports that the callback is done. This is why calls made in a callback run
  on the game's thread.
- **Outside a hook**: requests wait for the agent thread, which wakes up every vertical blank.
  It doesn't if the game has something other than a stack in `$sp` at that moment: the kernel saves the registers of an
  interrupted thread there. Ratchet & Clank does that while it draws. The agent then waits for the next vertical blank.
- **IOP side**: one thread polls the mailbox every 200 µs and wakes a worker per channel.

**Writes from the EE to IOP RAM can get lost.** PCSX2 drops them while the IOP has its cache
isolated, which happens during every module load. The agent reads each write back and repeats
it. Keep that in mind when you change `iop_wr` or `iop_copy`.

**The IOP can read old values.** Its data cache doesn't notice what the EE writes into IOP RAM. PCSX2
doesn't have this cache, the simulator in `./irxme test` does. So the core uses the mailbox only through uncached
addresses, and `read()` and `read_string()` bring the caller's buffer up to date before they return.

## Hooks

A hook replaces two instructions with a jump to a generated stub. The stub takes one of the
slots, saves the complete register set there and continues on the slot's own stack. The
original runs on the game's stack at the caller's depth, because some game threads have very
little to spare.

A native hook goes to EE code without the IOP. Its stub saves the registers that the original might have left alone, on the
game's stack, and calls the replacement with copies of eight stack arguments. `hook_jump` is only the jump.

## Plugins in main RAM

A `.ram` file is an EE program, linked for address 0, with a list of the places that contain addresses. The core asks for
memory, sends the file over in 1 KB pieces and lets the agent add the real address in those places. Afterwards nothing
of the plugin is left on the IOP. Its patches of the game are kept separate in the file and applied last.

`irxme` checks that list: it links every plugin a second time at another address, applies the list to the first version,
and stops if the two differ.

The EE code of an `.irx` is placed in the same way, but by `install()` in the plugin itself, so that works with every core. Its list
is smaller, because it is on the IOP for good: two bytes for most places (`include/irxme/payload.hpp`).

Plugins find each other by name. The agent keeps a list of names and addresses for `publish()` and `published()`.

The per-frame functions run in the agent thread, which comes before the game's threads. They go on working when the link breaks.

## When the link breaks

If the EE waits 10 s without any request, it declares the link dead: hooks pass straight
through, and the core prints the state of every channel. The same happens if the mailbox
disappears because the IOP was reset.

## Building

`tools/` is one program, `irxme`. It runs the ps2dev compilers and does what they can't:

- It writes the table of imported functions an IRX needs, from the functions the plugin really
  uses and PS2SDK's headers.
- It corrects the compiler's stack frames in EE code to multiples of 16 (`tools/build.cpp`).
- It turns the loader into a pnach and into codes for Neutrino (`tools/patches.cpp`).
- It contains the simulator and the tests.
- It fills `compiler/`, itself with the needed part of the compilers, for programs that build plugins
  ([the small compiler](TOOLCHAIN.md#the-small-compiler)).

Assembly is left only where C++ can't express something: register saving, stack switching and
kernel mode. It is inside the `.cpp` files.
