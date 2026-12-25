# From Rattle to ARM64, through C

Rattle's compiler makes code for x86-64 only. The Pi 3B+ needs ARM64. This folder takes the kernel's crates there by a detour: Rattle's
compiler writes each crate's MIR, which is the last form of a program before machine code, `mir2c.py` turns the MIR into plain C, and gcc
compiles the C for ARM64.

**The proofs are about the Rattle source. They say nothing about the C, nor about the ARM64 code.** What stands between a proven crate and
what the processor runs is listed below, and none of it is proven. What this folder has in place of a proof is a comparison: the same Rattle
source, built both ways, has to print the same bytes.

## What is here

| File | What it is |
|---|---|
| `mirread.py` | Reads a MIR file that `rattle mir` wrote. |
| `mir2c.py` | Turns MIR into one C file, from the functions that are named as roots and all that they reach. |
| `rt.h` | What the C needs: checked arithmetic, copies, and the f32 operations. It is for gcc, and uses gcc's extensions. |
| `mir.sh` | Writes the MIR of `core`, of the nine crates, and of any crates given after them. |
| `flags` | The options that gcc gets. |
| `test.sh` | The comparison. |
| `tests/` | The programs that are compared, each written once in Rattle with no `std`, with a small `main` in Rattle and one in C. |

The image for the Pi that is made this way is in [../pi/rattle](../pi/rattle/README.md).

## How to run it

It needs `rattle/build/rattle`, python3, gcc, `aarch64-linux-gnu-gcc` and `qemu-aarch64`.

    ./test.sh            # About half a minute. The interpreter runs on tests/edges.tape only.
    ./test.sh FOLDER     # The interpreter also runs on every FOLDER/progs.* that ../reference/modules.c wrote.

It ends with `PASS`, or stops at the first difference. It checks these:

| What | Compared |
|---|---|
| All nine crates, whole | Every function translates, and gcc compiles the C for x86-64 and for ARM64. Only what is below runs. |
| `words`: 41 lines | Rattle's own build of `../reference/words.rt`, Rattle's own build of `tests/words_lib.rt`, C on x86-64 with `-O2` and `-O0`, C on ARM64 in `qemu-aarch64`. |
| `clamp`, `bridge` with `memory`, `registry` with `gate`: 8140 lines | The same five, with `../reference/clamps.rt`, `bridges.rt` and `tables.rt`. |
| `machine`, `steps`, `memory`, `words`: the interpreter on each module of each tape | Rattle's own build of `../reference/modules.rt`, Rattle's own build of `tests/modules_lib.rt`, C on x86-64, C on ARM64. |
| A wrong translation | The C is changed so that `%` divides. The comparison has to notice. |
| A refusal | `core::sync` is asked for, which has atomics. `mir2c.py` has to refuse. |

With the 51 tapes that the kernel's tests of the interpreter left behind, 48 are whole and hold 47772 runs, and all print the same. `route`
is not compared here. It runs in the Pi image, where its text is compared with Rattle's own build of the same program.

### Where ARM64 and x86-64 differ

In 13 of those 47772 runs, ARM64 prints another number than x86-64. Each is a NaN that an f32 operation made: ARM64 makes `0x7fc00000`
and x86-64 makes `0xffc00000`. MIR lets an operation give any NaN, and Rattle's contract for these words says only that the answer is a
NaN, so both are right. To show that nothing else differs, `test.sh` also builds the ARM64 program with `-DRT_NAN_AS_X86`, which makes
`rt.h` give x86-64's NaN, and that build prints the same bytes in every run. The Pi image is built without it. A module that looks at the
bits of a NaN that it computed sees another number on the Pi than under Rattle's own build.

## What stands between the proofs and the processor

1. **Rattle's compiler, up to MIR.** The proofs are checked against the source. `rattle mir` is the same front end that makes the x86-64
   code, so this part is shared with every Rattle program.
2. **`mirread.py` and `mir2c.py`**, about 1300 lines of Python that nobody proved. They are written from the compiler's source and
   interpreter. A mistake in them makes wrong C without any error.
3. **`rt.h`**, about 100 lines of C.
4. **The layout.** Every type becomes a C struct, and the C compiler lays it out, not Rattle. This is sound only if memory is read at the
   type that it was written at, and never as another type or as bytes. `mir2c.py` does not check that. The nine crates never do it, as far
   as the comparison shows. Code that does, such as a transmute between two different structs or a cast of a pointer to another type, is
   translated wrongly without any error. The one transmute that is accepted is between types that differ only by wrappers of one field.
5. **gcc**, and its options. `-fno-strict-aliasing` is there because all pointers are `uint8_t *` and are cast where they are used.
   `-ffp-contract=off` keeps gcc from joining a multiplication and an addition into one operation, which would round once instead of twice.
6. **What surrounds the crates**: the `main` in C, and on the Pi the startup code, the UART and the demo's loop.

The proofs say that a crate never overflows, never reads out of bounds and never reaches what MIR leaves undefined, provided that its
caller keeps the crate's `requires`. The C still checks each of these and calls `rt_fault` if one happens. So a broken `requires`, or a
mistake in the translation that leads to one of them, stops the program instead of going on. A mistake that gives a wrong value does not
stop it.

## What `mir2c.py` covers

It reads the MIR of compiler `178810e5606b0129` and refuses any other, since the format has no promise of staying the same. It does not
check a file's checksum.

Every function that a root reaches is copied once for each set of generic arguments. A call of a trait's method is resolved to the
function at translation time. So the C has no generics, no tables of functions and no calls through pointers.

| Covered | |
|---|---|
| Types | `bool`, unit, integers of 8 to 64 bits, `usize`, f32 that may be NaN, pointers, named types with one or more variants, arrays, `MaybeUninit`. |
| Statements | Assign, Store, Call of a function or a method, WithStorage, Cond, Switch, Block, Loop, Exit, Return, Abort, Unreachable, and copying and filling bytes. |
| Integers | Add, subtract, multiply, strict and wrapping. Divide and remainder, strict. And, or, xor, not, negate. Shifts, strict and wrapping. Minimum, maximum, comparisons, casts. |
| f32 | Add, subtract, multiply, divide, square root, comparisons, to and from its bits, from i32, to i32 with saturation. |
| Values | Construct, Extract with a check of the variant, VariantOf, Load, AddressOf, VariantAt, SizeOf, AlignOf, consts. |
| Places | A field, an element of an array, and a step of a count of elements. |
| Statics | Of integers, arrays and named types. |

The nine crates use less than this: 320 functions and 203 types, no statics, and from `core` only slices, ranges, `Option` and the helpers
of f32.

It refuses, with an error that names the function, everything else. That includes:

- integers of 128 bits, f64, and vectors
- atomics, thread locals, system calls and foreign functions
- calls through a pointer or a table, witnesses that are passed at run time, and coroutines
- types with a tag of their own, chosen discriminants or a limited range of values, and types with no variants
- unaligned places, constants that hold a function or a table, floats in statics
- every intrinsic but `Addr`, `WithAddr`, `Repeat`, and `Transmute` between types that are the same but for wrappers of one field
- any statement, value, cast or operation that is not in the table above

So `std`, `alloc`, and anything that allocates or panics with a message do not translate. A crate has to be written against `core` alone,
as the nine are.

## What is not done

- No proof, and no check by a tool, that the C means what the MIR means. Translation validation of each function, or a translator written
  and proven in Rattle, would be the next step.
- The layout assumption in point 4 is not checked.
- `route` has no comparison in `test.sh`. It runs only in the Pi image's one scenario.
- The C is for gcc. clang would likely take it, and has not been tried.
- Nothing here has run on a real Pi. ARM64 means `qemu-aarch64` here, and `qemu-system-aarch64 -M raspi3b` for the image.
- The tests' Rattle programs and the demo are built with `--unproved`. They are drivers, and have no contracts.

## Checks that are left out

The C stops at what MIR calls undefined: an index past the end, a sum that doesn't fit. The proofs say that this never happens, as long as the
caller keeps what a function requires. `--proven CRATE,...` leaves those checks out of the named crates. It is for crates that only proven code
calls, so that what they require is proven too. `pi/screen/build.sh` names `machine`, `steps` and `words`, the interpreter. Everything that the C
glue calls itself, such as `whole` and `memory`, keeps its checks, because nothing proves that the glue keeps to the rules. What this rests on
besides the proofs is `mir2c.py` and the compiler, as before; but a mistake in those that a check would have stopped now goes on. The test images
of `pi/loop` and `pi/rattle` keep all checks.

`--inline NAME,...` puts a copy of a function in each place that calls it. `machine::act` needs it: in each copy the word is a known one.

`--twice CRATE,...` writes a crate's functions twice. `memory_write` keeps its checks, and is what the glue calls. `memory_write_bare` has
none, and only functions without checks call it, such as the interpreter's `store`: there the proofs cover what it requires. `pi/screen/build.sh`
names `memory`, since every load and store of a module goes through it.

`--wide NAME,...` gives an enum without fields 8 bytes, not 4. `steps::Trap` needs it. What a step comes to is either a number of 8 bytes or
a trap, in one union. With a trap of 4 bytes the compiler kept that result in memory, and wrote and read it at every step; with both as wide
it stays in registers.

`pi/screen/build.sh` also compiles `run.c` together with the translated crates, as one file, with `whole::turn` and `whole::resume` put in
place. The glue asks for turn after turn with the same forty slices, and the compiler then sets them up once.

Together these take a step of a module from about 83 instructions to about 68, counted in QEMU while USB is polled.

The interpreter also takes the step that most often comes next at once (`machine::after_get` and the others, all put in place with
`--inline`): after `get` it looks whether `push` follows, after that whether `add` does, and so on. While USB is polled, 4 steps of 10 are
taken that way, and not through the table of all words. In QEMU that is 2 instructions of 100 less. It is there for the processor of the
Pi, which guesses badly where a jump through a table goes; what it gains there is measured on the Pi.
