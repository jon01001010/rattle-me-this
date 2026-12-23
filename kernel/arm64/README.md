# From Rattle to ARM64, with no C

[../arm](../arm/README.md) takes the kernel's proven crates to the Raspberry Pi 3B+ through C and gcc. This folder takes them there
directly: Rattle's MIR, which is the last form of a program before machine code, becomes ARM64 machine code, and neither C nor gcc touches
those crates. It is for that one board: a Cortex-A53, ARMv8.0-A, little-endian, one core, no operating system.

**Nothing here is proven yet.** This is the first of three steps: the compiler, with tests. The second is an exact model of the few
instructions that it uses, and the third is a proof that the code does what the MIR says. The compiler is written so that the last two stay
small: it uses 47 instruction forms, and most of it is Rattle's own bootstrap backend, whose meaning Rattle has written down already.

## What is here

The compiler is written in AnTT, the language of Rattle's proofs. `antt`, Rattle's proof checker, runs it by evaluating it.

| File | What it is |
|---|---|
| `src/Core.antt`, `src/Core/` | The core: instructions, encoder, and the code for words, commands, calls and control. |
| `src/Float32.antt`, `src/Float32/` | The piece for floats of 32 bits. |
| `src/Pieces.antt` | The list of pieces. |
| `src/Program.antt`, `src/Survey.antt` | A whole program: what a function needs, which group of instructions is missing if it is refused, and the bytes of all items. |
| `src/Check.antt`, `src/Checks.antt`, and `Check.antt` of each piece | The encoder check. No code comes from these. |
| `compile.py` | Drives it all and writes `image.S` (numbers only) and `direct.h` (for the C around it). |
| `reach.py`, `header.py` | Its helpers: what the roots reach, and the header. |
| `direct.S` | How C calls the code. |
| `forms.py` | Compares the encoder with the GNU assembler, and counts instruction forms. |
| `test.sh`, `tests/` | The tests. |

`src/` has 1800 lines, of which 1500 are the compiler and 300 the encoder check. The Python has 770 lines.

Used as they are, without a copy or a change, from `rattle/`:

- **the bootstrap backend**, `rattle/bootstrap/backend`: 26 modules, 3600 lines. They turn MIR into *words* and *commands*, a small language
  of numbers, loads, stores and copies in which nothing is about a processor, and they plan each frame. What isn't used is about 1100
  lines: its linker, its runtime, and its last stage for programs and statements. Its x86 stage, `X64.antt` and `Commands.antt`, comes along because modules
  that are used import from it, but no code comes from it.
- the MIR's own definition, `rattle/logic/semantics/language`
- the compiler's front end up to MIR, and `compiler/cli/listing` and `bootstrap/recheck/quote.awk`, which write MIR as AnTT terms. Rattle
  uses these for its own recheck.

## How to run it

It needs `rattle/build/rattle` and `antt`, python3, `aarch64-linux-gnu-gcc`, `qemu-aarch64` and `qemu-system-aarch64`.

    ./test.sh              # about two minutes
    ./test.sh FOLDER       # the interpreter also runs on every FOLDER/progs.* that ../reference/modules.c wrote
    ./test.sh --screen     # instead: the four images of ../pi/screen, in about three and a half minutes

    ROUTE=direct ../pi/loop/build.sh FOLDER            # the image of ../pi/loop. Without ROUTE it goes through C, as before
    ROUTE=direct ../pi/screen/build.sh FOLDER SCRIPT   # the same for ../pi/screen

    ./compile.py OUT ROOT... [-- NAME=ROOT.rt[,DEPENDENCY...]...]

What `test.sh` checks:

| What | Result |
|---|---|
| The encoder | 38137 instructions, of all 47 forms, with every register in every place and the ends of every number: the same words as the GNU assembler makes. No word is of two forms. |
| `clamp`, with the core alone | 5121 lines, the same as from Rattle's own build |
| `tests/more_lib.rt`, with the core alone: what the kernel doesn't use, such as numbers of 128 bits, counting bits, copies of odd sizes, calls through pointers and tables | 6 lines, the same |
| `words` | 41 lines, the same as from Rattle and through C |
| `clamp`, `bridge` with `memory`, `registry` with `gate` | 8140 lines, the same as from Rattle and through C |
| The interpreter on `../arm/tests/edges.tape` | 18 runs, the same as from Rattle and through C |
| A fault in the translation, and one in the encoder | Both noticed |
| A program with floats and no piece for them, and atomics | Refused, with the function, the missing group and the statement |
| The image of `../pi/loop` | The serial text is exactly `expected.txt`. So it is with the processor set to fault at every address that isn't aligned. |

With the 48 whole tapes that the kernel's tests of the interpreter left behind, 47772 runs print the same as through C on ARM64. 13 of them
differ from x86-64, by the NaN that ARM64 makes; [../arm/README.md](../arm/README.md) says why both are right.

### The screen, and what doesn't pass

`ROUTE=direct ../pi/screen/test.sh` passes `gfx`, `desktop` and `live`, with the same sums as through C. **It fails at `usb`.** That test
sends clicks and keys of QEMU's USB mouse and keyboard at fixed times, 0.3 to 0.6 seconds apart. The desktop takes about 0.3 seconds for a
turn here, against 0.06 through C, so it reads a press and its release at once, and loses clicks. With the same image and the waits three
times as long, `usb` passes with all its checks, which `test.sh --screen` shows. Waits 1.8 times as long were enough and 1.4 times were not. So code that is about
twice as fast would pass. The cure is a piece that keeps values in registers, and it is not built.

## Speed and size

All in QEMU, which says little about the real board. Nothing here has run on a real Pi.

| | Through C, `-O2` | Direct |
|---|---|---|
| `crates`, 8140 lines | 3.4 to 4.6 s | 22 to 27 s |
| the interpreter's 48 tapes | 31 s | 198 s |
| `desktop_pump`, one turn of the desktop | about 60 ms | 300 ms |
| `kernel8.img` of `../pi/loop` | 67400 bytes | 266382 bytes |
| code of the full kernel, as in `../pi/screen` | 68 KB (257 KB with `-O0`) | 273 KB |

It is slow because every value goes back to memory after each step. No value stays in a register from one statement to the next.

## The pieces

Instructions come in pieces. The core has integers, memory and control. Everything else is a piece of its own, in its own folder. The last
column counts instructions in the full kernel, which is `whole` and all below it, as in `../pi/screen`: 335 functions, 68276 instructions.

| Piece | Forms | In the full kernel |
|---|---|---|
| **core** | 34 | 68218 instructions of 32 forms |
| | `ldr x`, `str x` | 19225, 16735 |
| | `ldr w`, `str w`, `ldrb`, `strb`, `ldrh`, `strh` | 1316, 926, 2216, 2319, 18, 18 |
| | `movz`, `movk` | 4349, 831 |
| | `add imm`, `sub imm`, `add`, `sub`, `mul`, `udiv`, `umulh` | 5444, 1177, 1283, 801, 381, 52, 0 |
| | `and`, `orr`, `eor`, `lsl`, `lsr`, `asr` | 6, 1, 228, 1, 3, 0 |
| | `ubfm #0`, `sbfm #0`, which keep the low bits | 713, 1 |
| | `cmp`, `cset eq`, `cset lo`, `cset lt` | 1381, 581, 466, 335 |
| | `cbz`, `b`, `blr`, `ret`, `brk` | 2885, 2773, 747, 671, 335 |
| **f32** | 13 | 58 instructions of 13 forms |
| | `fmov s, w`, `fmov w, s` | 28, 6 |
| | `fadd`, `fsub`, `fmul`, `fdiv`, `fsqrt` | 1 each |
| | `fcmp`, `cset ne`, `cset gt`, `cset ge` (and the core's `cset eq`) | 9, 2, 4, 2 |
| | `scvtf`, `fcvtzs` | 1, 1 |

That is 35 mnemonics in the full kernel. gcc uses 55 for the same crates with `-O0`, and 77 with `-O2`.

Possible later, and not built. Code that needs one of the first four is refused by name.

- floats of 64 bits
- atomics. ARMv8.0 has only the pairs of load-exclusive and store-exclusive, and the A53 has no LSE instructions.
- vectors (SIMD)
- a runtime: system calls, threads, pages, thread locals
- faster forms: values kept in registers, `cmp` with a constant, a jump on a condition, `bl` and `adr`, a register plus a register as an address

### How to add a piece

1. Make a folder beside `src/Float32`, with its instructions and their encoder, and a `Lowering`: a function that gets a statement and gives
   its code, or `none` if the statement isn't its own. `Float32/Lowering.antt` is the example, in 113 lines.
2. Keep the contract that `src/Core/Control.antt` states above `Lowering`. The code may change `x0` to `x11`, the flags, the temporaries and registers that no
   other piece uses. It leaves `x26` to `x28` and `x30` alone, and falls out at its end.
3. Name it in `src/Pieces.antt`. That is the one place that the compiler looks at. The core asks the pieces, in order, only for a statement that it doesn't have
   itself, so no code of the core or of another piece changes.
4. Write its `Check.antt`, with the forms and the instructions to compare, and name it in `src/Checks.antt`.
5. In steps 2 and 3 its folder also gets the meaning of its instructions, and the proof that its code does what its statements mean. Every
   function of `Core/Control.antt` takes the list of pieces as an argument, so the core's proof can be made once for any list whose pieces keep the
   contract.

A faster form for something that the core has already is the one case that needs more: it has to be asked before the core. `statement_code`
in `Core/Control.antt` is the place for that.

## How the code looks

- `x0` has the value at hand, `x1` to `x6` other operands, `x8` the address of a call's result, and `x9` to `x11` are scratch. Arguments go in
  `x0` to `x5` and then on the stack, a word each: a value, or its address.
- `x26` is the blob's first byte, `x27` the stack's limit, `x28` the frame, `x30` the return address. The hardware's stack pointer is
  never used, since it has rules of its own.
- Each function checks at its start that its frame fits, and else stops with `brk 2`.
- Loads and stores have only the form with a constant that is a multiple of the width. An address whose alignment isn't known is tested as the code
  runs, and if it doesn't suit, the bytes go one at a time. The Pi's images need this where the MMU is off, since memory faults there at
  what isn't aligned.
- Nothing in it depends on where it lies, but for addresses in constant tables, which the assembler fills in.
- The two errata of the A53 that gcc has options for, 843419 and 835769, need an `adrp` or a multiply-accumulate of 64 bits.
  There is no `adrp`, and `mul` is a multiply-accumulate with the zero register, which the second erratum excludes.

## What stands between the proofs and the processor now

The proofs are about the Rattle source. For the crates that go this way, `mir2c.py`, `rt.h`, C's layout of the types and gcc are no longer
in between. What is, and none of it is proven:

1. **Rattle's compiler, up to MIR**, as for every Rattle program.
2. **`listing` and `quote.awk`**, which write the MIR as AnTT terms. It is one more path from MIR to text. Rattle trusts it for its own recheck.
3. **`src/`**, the ARM64 stage, and the backend's modules that it uses. Rattle has a proof about those modules, but it is part of a proof about
   x86-64 code, and it says nothing about this use of them until step 3.
4. **`antt`**, which evaluates all this. That includes its cache and its native code for numbers.
5. **`compile.py`**, for writing each item's numbers at the offset that `src/` was told, and each root's name at its own offset. It stops at an overlap, at a
   size that isn't as computed, and at two items with the same hash.
6. **`header.py`**, for the C types and names. They come from `mir2c.py`'s names and Rattle's own offsets, and the C compiler checks each size and
   each field's offset. The meaning of a field, such as which number is which variant, is not checked.
7. **`direct.S`**, 53 lines, which switches to the code's own stack of 1 MiB and calls it.
8. **The GNU assembler and linker**, for `.word`, `.org` and the few addresses.
9. **What surrounds the crates**: the C of `main`, the drivers and the start code, as before. gcc compiles these.

## What is not covered

- **No proof** of the ARM64 code, and no model of the instructions.
- **`usb` of `../pi/screen/test.sh` fails**, for speed, as said above. That is why C stays the default.
- **No check as the code runs of what MIR leaves undefined.** The C route stops at a broken `requires`; here it goes on with
  some number. For example, Rattle's `as` may not change the number, and code that is built unproved and breaks this gets the low bits here and something
  else on x86-64. The proven crates never do it if their callers keep the `requires`. An overflow of the stack still stops.
- A static that is written is refused. So is anything from the list of possible pieces.
- Not tested, since neither the kernel nor `tests/more_lib.rt` has it: comparing bytes by the MIR's own operation.
- `../pi/loop/test.sh` plants its faults in the C, so it is about the C route only. `test.sh` here has its own.
- One core, and one call at a time: the code has one stack, which starts anew at each call from C. An interrupt handler must not call it.
- Nothing has run on a real Pi.

## What steps 2 and 3 need

Lines are of `rattle/bootstrap/proof/src` unless another folder is named.

**Step 2, the model.** `rattle/compiler/backend/refinement/function` (6300 lines) says what it means that machine code does what MIR says, for
any processor: `Processor.antt` there is a record with the registers, what a step does, when it may run, and what holds at a call and a
return. So the model is an ARM64 value of that record: a state of 15 registers, 4 flags, `s0`, `s1` and memory, one clause for each of the 47
forms, the encoder's inverse on these forms, and the convention of `Core/Calls.antt`. The forms were chosen for this. Each does one thing, no address
is written back, only `cmp` and `fcmp` set flags and only `cset` reads them, and only `cbz`, `b`, `blr` and `ret` jump. `ldr` and `str` have to require an aligned
address. The model should also be compared with a processor, at least QEMU's, on many states.

**Step 3, the proof.**

| Part | Lines | For ARM64 |
|---|---|---|
| `Machine/Meaning`, `Machine/Scene`, `Machine/Words`: what words and commands mean | 720 | Unchanged. This is what the ARM64 stage has to meet. |
| `Arithmetic` and `Arithmetic/*`: that the words for each operator compute it | 3480 | Unchanged. They name nothing of x86-64. |
| `Control/Floats/RoundTrip`, `Encodings/Plans`, `Encodings/Shapes`, `Objects/Levels`, `Objects/Settled` | 550 | Unchanged. |
| `Encodings`, `Objects`, `Data/Constants`, `Data/Encoding`, `Operands/Constants`, `Simple/Computed`, `Simple/Wholes`, `Simple/Signs`, `Simple/Bulk/Ordering`: how values lie in memory | 8750, 400 of them counted above | The proofs should stay. They name no register, but they import how x86-64's convention says that a value lies in memory (`Holds`, `word_bytes`, `type_size`). ARM64 can use the same definitions, since both are little-endian and Rattle's layouts are the same. |
| `Activation`, `Operands`, the rest of `Simple`, `Invariant`, `Host`, most of `Control`: that statements do what MIR says, given that words and commands do | about 15500 | To be stated again over the new state. Most steps of the arguments stay, since they go through words and commands. |
| `Control/Entering`, `Calls`, `Passing`, `Returning`, `Arguments`, `Routines`, `Floats`, and `Data/Tables`, `Data/Descriptors` | in those 15500 | To be done again: the registers and the frame differ. |
| `Machine/X64/*`, `Machine/Commands/*`, `Machine/Encoder`, `Machine/Placed`, `Machine/Processor`: that code does what words and commands mean | 5390 | To be done again, for `Core/Words`, `Core/Commands` and the encoder. This is the heart of step 3. |
| `Link/*`, `Runtime/*`, `Theorem/*`, `Functions`, `Index`: the ELF file, its start code and the final theorem | 3900 | Not needed as they are. In their place comes a small statement about a blob at one address, and about `direct.S`. |
| `Control/Atomics/*`, `Simple/Vectors/*` | 2550 | Not needed until there are such pieces. |

Two things to settle first. The MIR is made for the target x86-64, as in `../arm`; no crate here depends on it, but the theorem names the
target. And `image.S` has to become a value in AnTT, so that the proof is about the bytes that are linked and not only about `src/`.
