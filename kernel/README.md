# A kernel with a proven core

The goal is a small kernel for the Raspberry Pi 3B+ whose decisions are written in Rattle and proven. It follows the design of
NEos, whose kernel is a trampoline: everything else is a module, and the kernel decides who may call what.

**Status: the call gate (`gate/`), the clamps (`clamp/`), registration (`registry/`), the bridge (`bridge/`) a module's memory (`memory/`) and NB's whole-number words (`words/`) are proven (2026-12-22, with no axioms of our own).** Everything else is still to do. `reference/` holds answers from NEos's C.

## What a proof would and would not cover

| Part | On the Pi |
|---|---|
| Who may call what, and domains | **Proven** |
| Clamps and nesting | **Proven** |
| Registering modules and functions | **Proven** |
| The bridge that copies text and buffers between modules | **Proven** |
| Queues between cores | To be proven, later |
| Each module's memory, apart from all others | **Proven** |
| NB's whole-number words | **Proven** |
| The rest of NB's interpreter: whatever bytecode it gets, a module reaches memory only through that | To be proven, next |
| NB's parser and bytecode maker | To be written |
| NB's checker | Stays the module `checker.nb`. No proof relies on it. |
| Translation from Rattle's MIR through C to ARM64 | Tested, not proven |
| A generator of our own from MIR to ARM64, later | To be proven, if [step 10](PLAN.md#step-10-prove-the-arm64-code) works out |
| Boot, MMU, exceptions, timer, UART | Trusted, and kept small |

Rattle's own theorem about executables covers x86-64 Linux only, and Rattle has no model of ARM64 or of the Pi's hardware.
See also [Rattle's threat model](../rattle/docs/THREAT_MODEL.md).

## The gate's rules

**A new module is fenced until the person accepts it. A fenced one has nothing to call, and nothing can call it.**

| In words | Where it is proven, for any number of modules and functions |
|---|---|
| A call only ever goes to a function with that name, in the caller's own domain, and it is the only one there. | `find`, clause `one` |
| If the gate finds nothing, there is nothing by that name in the caller's domain. | `find`, clause `nothing` |
| If it says that there are several, there are at least two, and the call is refused. | `find`, clause `several` |
| A fenced module can call nothing. | `fenced_has_nothing_to_call` |
| Nobody can call a fenced module's functions, not even the system. | `nothing_calls_a_fenced_one` |
| After `fence`, a module is fenced. | `fence`, `fence_fences` |
| Accepting or fencing a module moves no other. | `accept`, `fence`, `others_stay` |

The first three and `accept` and `fence` are contracts in `gate/src/lib.rt`. The others are theorems in `gate/proofs/Lib.antt`.

**What this doesn't say yet:**

- That `accept` runs only for the person's own key or tap. As in NEos, that is checked outside the gate. What is proven is that a fenced
  module can't call it, since it can't call anything. Code that the person has accepted is trusted.
- That every call goes through `find`, and only to a module that is ready.
- That a module reaches memory only through `memory/`. That is the interpreter's part.

NEos's gate also has shares between domains, and an exception for a module's own functions. This one needs neither: nothing is shared, and
a module's calls to itself don't go through the gate.

```sh
bazel build //gate                  # the verdict: about 5 minutes the first time, and then seconds
bazel run //gate:gate.dev           # the quick check, while editing
python3 break.py gate               # breaks it in 18 ways, and checks that each is refused. Also `clamp` and `registry`, in 17 each, `bridge`, in 24, `memory`, in 24, and `words`, in 20.
```

A refusal by `break.py` means that the proof no longer fits the code, which a harmless change can cause too.

[The plan](PLAN.md#step-2-set-up-bazel) says how to get Bazel, and `rattle/tools/prebuilt/rattle.sh get` fetches the compiler. Copy it to
`rattle/build/rattle` for Bazel.

## The clamps' rules

**The guard, a module, decides which clamp each module gets, and when. The kernel decides nothing.** It counts the calls, and holds a module
to the clamp that it was given. So `guard.nb` stays as it is.

| In words | Where it is proven |
|---|---|
| An open module is never held. | `open_is_never_held` |
| However many calls a module tries in a second, no more than its budget go. | `never_past_its_budget` |
| One held to `own` changes no other module's file. | `own_changes_no_other` |
| A `hard` one also calls only what is on its list. | `hard_calls_its_list` |
| A clamped module changes no clamp. | `may_change_clamps` |
| Calls nest at most 32 deep, and coming back takes off exactly one. | `enter`, `leave` |

The answers equal those of NEos's C for 87,040 calls (`reference/clamps.c` and `clamps.rt`).

- "A second" is one of the clock's. A burst at the end of one and another at the start of the next can come close together, as in NEos.
- Whether a function is on the list, and whether it changes another module's file, come from outside, and aren't proven here.
- NEos's 1,000 calls a second for modules outside the system isn't here: they are fenced, and run nothing.

## Registration's rules

They are those of `register_locked`, `register_fn_locked`, `kernel_unregister_module` and `kernel_mark_ready` in NEos's `kernel.c`.

| In words | Where it is proven |
|---|---|
| A new module is fenced, still loading, and has the guard's clamp for new ones. | `add_module`, `starts_fenced` |
| It has no functions, whoever had its slot before. | `starts_with_nothing` |
| No two modules have one name, and no module has two functions with one name. | `Sound`, kept by all four |
| Every function belongs to a module that is there. | `Sound` |
| A module leaves only when no call of it is running or waiting, and none of its functions stays. | `remove_module`, `leaves_nothing` |
| What is refused changes nothing. | The clauses `refused` and `stays` |

`reference/tables.rt` makes the checks of NEos's `tests/test_ktables.c` with 1,000 modules, and all pass.

- It differs from NEos in two ways: the tables have a fixed size, and it searches them one by one instead of by a hash. Speed comes later.
- A name is a number here. Nothing yet turns the text of a name into its number.
- `pending`, the calls that run or wait, is to be kept by the code that makes the calls, which isn't written yet.
- Handing out default settings isn't the kernel's work. The module `register.nb` does it.

## The bridge's rules

Modules share no memory, so what a `str`, `buf` or `out` argument points at is copied over. These are the six rules of NEos's
`shell/bridge_core.h`, where CBMC checks them for small sizes. Here they hold for every size.

| In words | Where it is proven |
|---|---|
| **W.** The callee's memory changes only inside its bridge. | `put`, clause `only_the_bridge` |
| **L.** The callee is told no more than it gets, and gets no more than the caller said. | `Planned.told`, `Right.paired` |
| **Z.** A text ends in 0, even if it was cut. | `a_text_has_its_end` |
| **O.** No byte is in two arguments. | `no_byte_is_in_two` |
| **B.** A pointer argument reaches the callee pointing at its copy, or nowhere. | `put`, clause `pointers`; `point`, clause `pointers` |
| **F.** The caller's memory changes only inside its own `out` arguments. | `give` |

Three more are proven, which NEos doesn't list: what arrives is byte for byte what the caller had (`collect`, clause `staged`, and `put`,
clause `placed`), the answer that the caller gets is what the callee wrote (`give`), and no argument is dropped without a word: the call
is refused instead (`Planned.all`).

As in NEos, the bridge reaches a module's memory only through that memory's own `read_byte` and `write`. So whatever it does for one module,
it can't touch another's (clauses `step` of `put` and `give`).

3,000 calls gave the same arguments and the same memory on both sides as NEos's C (`reference/bridges.c` and `bridges.rt`). 347 of them
were refused, and 529 had something cut.

- The limits are NEos's: 4 pointer arguments for a call, and 4 KB for each.
- **Rule O is about one call.** If a module is called again before its first call is done, and together they carry more than the bridge
  holds, then the later one starts at the base again, over the first one's arguments. That is so in NEos too.
- If no frame is free for the arguments, all of them point nowhere, and `put` says so. NEos decides that for each argument by itself.
- If no frame is free for an answer, `give` says so. NEos drops it without a word.
- The code that calls has to leave out the copy back for a callee without a bridge, and to say where the bridge lies. It isn't written yet.
- An `extern` line whose length is itself a pointer refuses the call. NEos takes for granted that there is none.

## A module's memory

As in NEos, `memory: N` says how far a module's addresses go, in pages of 64 KB. It holds only the granules of 4 KB where it wrote, and the
rest reads as 0.

| In words | Where it is proven |
|---|---|
| **Whatever a module does, each byte of every other module stays as it was.** | `others_are_untouched` |
| No frame belongs to two modules, or to one module twice. | `no_frame_has_two` |
| A module never sees what another left: what it hasn't written reads as 0. | `starts_with_zeros`, `growing_adds_zeros`, `hold` |
| **M1, M2.** An access that goes through is all inside the module's addresses, and in frames that it holds. | `write`, `read`, `Sound.mine` |
| **M3.** One is refused only if it goes past them, or if no frame is free. Then it writes nothing. | `write`, clauses `outside`, `full`, `nothing` |
| **M4.** Each address reads back what was last written there, and no write changes another address. | `write`, `read`, `grow` |
| When a module goes, none of its frames stays taken, and the others keep theirs. | `release`, `others_outlive_it` |

M1 to M5 are the rules of NEos's `tests/cbmc/mem.c`. After 60,000 steps of three modules, all answers and all their memory equal those of
NEos's C (`reference/memories.c` and `memories.rt`).

**What differs from NEos,** none of which a module can see:

- NEos keeps a module's memory in two blocks that grow, move and join, and M5 is about their order. Here all frames lie in one pool, and
  each says whose it is. So nothing moves, no large block is needed, and M5 becomes `no_frame_has_two`. They have the size of the
  Pi's own pages, so its hardware could check the same borders later.
- Reading what isn't held takes no frame. In NEos a load takes a granule too.

**What is still missing:**

- Whoever calls these functions has to pass the module's own number, map and pages. That will be the interpreter's part.
- Looking for a free frame goes through all of them, and each byte is looked up by itself. Speed comes later.
- NEos also gives modules outside the system 1,024 pages together. Here they are fenced, and run nothing.

## NB's number words

`words/` has the 23 words that make one whole number of two, such as `add`, `div` and `shr_u`, and `eqz`. `specs.answer` says what each
means. It was written from NB's dictionary, not from the C code.

- `work` gives exactly that answer, for all values of 32 bits. `word_of` knows exactly these words by their numbers.
- As in NEos, a division by 0 stops the module, and so does the smallest number divided by -1. `mod` by -1 gives 0. Shifts count modulo 32.
- NEos's own interpreter, running NB text, gives the same answers to 6,304 pairs of values for each word (`reference/words.c`, `words.rt`).
- The words for `f32`, such as `fadd`, aren't here yet.

## Order of work

1. The call gate and domains.
2. The registry ✅, the bridge ✅, a module's memory ✅, NB's number words ✅, NB's interpreter and the queues, still without hardware.
3. A thin layer for the Pi that boots and calls the proven core.

[The architecture](ARCHITECTURE.md) is what we follow, and [the plan](PLAN.md) has the steps, commands and checks.

## Reference

`reference/gate_core.h` is copied unchanged from NEos (`neos-os-`, commit 7bb88b4), which is under MIT or Apache-2.0.
`reference/answers.c` prints its answers for 1,008 cases of `gate_visible` and `gate_share`, and checks them against rules N, D and F
and part of S, restated separately. `answers.txt` is its output.

```sh
cc -O2 reference/answers.c -o /tmp/answers && /tmp/answers | cmp - reference/answers.txt
```
