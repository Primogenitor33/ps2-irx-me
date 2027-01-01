# Port a pnach

A pnach that only changes values needs no port; it works next to the loader. Porting
pays off when it uses **code caves**: unused parts of the executable that hold extra
code. Caves are small, two mods can claim the same one, and "unused" is a guess. A
plugin gets memory of its own.

## Sort the patch lines

Disassemble the words (Ghidra, or `mips64r5900el-ps2-elf-objdump -D -b binary -m mips:5900 -EL`)
and sort them:

1. **In-place edits**: they replace a game instruction or value. They stay where they are.
2. **Cave code and data**: new content in an unused place. This moves.
3. **References to a cave**: `j` or `jal` into it, `lui` + `addiu`/`ori`/`lw`/`sw` pairs that
   build its address, pointers to it. These change.

Ignore a line that moves the heap, such as `00AACC80` to `0077F494` in Persona 3 FES. It
reserves memory, which the loader already does.

## Write it as assembly

Say the pnach jumps from `00123458` to a cave at `0069ABE0` that counts something and
jumps back:

<!-- test:ee/payload.cpp -->
```cpp
// ee/payload.cpp
#include <irxme_ee.hpp>

IRXME_EE_SLOT(1)

IRXME_FIRST_VARIABLES("counter = " IRXME_EE_BASE_TEXT "\n .word 0, 0, 0, 0");

IRXME_CODE(R"(
count_it:
	lui   $2, )" HI(counter) R"(
	lw    $3, )" LO(counter) R"(($2)
	addiu $3, $3, 1
	sw    $3, )" LO(counter) R"(($2)
	lw    $4, 0x10($16)          # the instruction the jump replaced
	j     0x00123460
	nop
)");

IRXME_PATCH(00123458, R"(
	j     count_it
	nop
)");
```

- `IRXME_CODE` goes to your own memory, `IRXME_PATCH` to that address in the game.
- Labels replace every cave address.
- `IRXME_FIRST_VARIABLES` puts variables at exactly the start of your memory, so `HI`/`LO` work even if the `lui` and
  its partner are in different patches. It needs a fixed place, `IRXME_EE_SLOT`, different for every plugin that has one. Leave both out if you can. Within one block `%hi(label)` and
  `%lo(label)` are fine too.
- **You write the delay slots.** Mind caves whose last
  jump relies on the zero that happens to follow it. Add the `nop`.
- Write in-place branches as `.word 0x...`, because their targets are relative.

`main.cpp` is one call:

<!-- test:main.cpp -->
```cpp
#include <irxme.hpp>
#include <ee.hpp>

IRXME_PLUGIN("mymod", 1, 0)
{
	int r = irxme::install(ee::payload);

	if (r < 0) printf("[mymod] install failed: %x\n", r);
	return MODULE_NO_RESIDENT_END;   // all code is on the EE now
}
```

If the cave is easy to understand, write it in C++ instead: a function with `IRXME_EXPORT`, and
[`hook_native`](PLUGIN_GUIDE.md#ee-code) to reach it. Assembly that goes on somewhere else instead of returning needs `hook_jump`. `IRXME_REPLACE` changes a single word.

## Things to check

- **Stack frames must be multiples of 16**: `addiu $sp, $sp, -8` or `-24` can freeze the game at
  random, in a pnach as well.
- **`patch=1` lines are rewritten every frame, a plugin applies them once.** That is the
  same thing for code and constant data. If the game itself changes the value, use
  `on_frame` or hook the code that writes it.
- **Later lines win.** If a pnach writes an address twice, port only the last one.
- **`extended` codes** starting with `2` are plain 32-bit writes to the remaining address.
  Other types are conditions or loops and must be written as code.
- **Two mods at one address** still conflict, port or not. That needs a merge by hand.
- **Compare the result.** `ee.hpp`, in the plugin's `build` folder, contains the final words. Each
  should equal the pnach apart from the references that moved.
- Turn the pnach off when you test the plugin.
