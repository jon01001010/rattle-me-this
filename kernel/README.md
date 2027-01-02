# A kernel with a proven core

The goal is a small kernel for the Raspberry Pi 3B+ whose decisions are written in Rattle and proven. It follows the design of
NEos, whose kernel is a trampoline: everything else is a module, and the kernel decides who may call what.

**Status: the call gate (`gate/`), the clamps (`clamp/`), registration (`registry/`), the bridge (`bridge/`), a module's memory (`memory/`) NB's interpreter (`words/`, `steps/`, `machine/`) the routing of a call (`route/`) one call from request to answer (`call/`) the reader of built modules (`built/`) the hardware check (`hardware/`) and the loop that ties them together (`whole/`) are proven (2026-12-23, with no axioms of our own).** Everything else is still to do. `reference/` holds answers from NEos's C.

## What a proof would and would not cover

| Part | On the Pi |
|---|---|
| Who may call what, and domains | **Proven** |
| Clamps and nesting | **Proven** |
| Registering modules and functions | **Proven** |
| The bridge that copies text and buffers between modules | **Proven** |
| Queues between cores | The ring is proven (`queue/`). Requests, placement and the loop's use of it are to come |
| Each module's memory, apart from all others | **Proven** |
| NB's interpreter: whatever bytecode it gets, a module reaches memory only through that | **Proven** |
| NB's parser and bytecode maker | Proven safe on any text (`parse/`, `literal/`), and the same bytes as NEos on every case tried |
| NB's checker | Stays the module `checker.nb`. No proof relies on it. |
| Translation from Rattle's MIR through C to ARM64 | Tested, not proven |
| Our own way from MIR to ARM64, [`arm64/`](arm64/README.md) | Built and tested, and not the default. To be proven, if [step 10](PLAN.md#step-10-prove-the-arm64-code) works out |
| Boot, MMU, exceptions, timer, UART | Trusted, and kept small |

Rattle's own theorem about executables covers x86-64 Linux only, and Rattle has no model of ARM64 or of the Pi's hardware.
See also [Rattle's threat model](../rattle/docs/THREAT_MODEL.md).

## The gate's rules

**A new module is fenced until the person accepts it. A fenced one has nothing to call, and nothing can call it.**

| In words | Where it is proven, for any number of modules and functions |
|---|---|
| A call only ever goes to a function with that name, in the caller's own domain, and it is the only one there. | `lookup` and `find`, clause `one` |
| If the gate finds nothing, there is nothing by that name in the caller's domain. | `lookup` and `find`, clause `nothing` |
| If it says that there are several, there are at least two, and the call is refused. | `lookup` and `find`, clause `several` |
| A fenced module can call nothing. | `fenced_has_nothing_to_call` |
| Nobody can call a fenced module's functions, not even the system. | `nothing_calls_a_fenced_one` |
| After `fence`, a module is fenced. | `fence`, `fence_fences` |
| Accepting or fencing a module moves no other. | `accept`, `fence`, `others_stay` |

Calls use `lookup`. It goes only over the functions that have the name: `index` chains them (`specs.Indexed`), and the loop asks that
its tables are chained. `find` goes over all functions, for whoever has no index. The domain is read at each call, so accepting or
fencing a module needs no new index. Any other change of the functions does.

The first three and `accept` and `fence` are contracts in `gate/src/lib.rt`. The others are theorems in `gate/proofs/Lib.antt`.

**What this doesn't say yet:**

- That `accept` runs only for the person's own key or tap. As in NEos, that is checked outside the gate. What is proven is that a fenced
  module can't call it, since it can't call anything. Code that the person has accepted is trusted.
- That every call goes through the gate, and only to a module that is ready.

NEos's gate also has shares between domains, and an exception for a module's own functions. This one needs neither: nothing is shared, and
a module's calls to itself don't go through the gate.

```sh
bazel build //gate                  # the verdict: about 5 minutes the first time, and then seconds
bazel run //gate:gate.dev           # the quick check, while editing
python3 break.py gate               # breaks it in 18 ways, and checks that each is refused. Also `clamp` and `registry`, in 17 each, `bridge`, in 24, `memory`, in 24, `words`, in 27, `steps`, in 25, `machine`, in 23, `route`, in 31, and `call`, in 17.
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

- It differs from NEos in two ways: the tables have a fixed size, and registering searches them one by one instead of by a
  hash. Calls don't: see `lookup` above.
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

As in NEos, `memory: N` says how far a module's addresses go, in pages of 64 KB, and it can ask for more, up to 3,072 pages (192 MB). It holds only the granules of 4 KB where it wrote, and the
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

- Whoever calls these functions has to pass the module's own number, map and pages. The interpreter passes on what the kernel gives it.
- Looking for a free frame begins behind the frame of the granule before, so filling memory from one end to the other is quick (191 MB in
  0.44 s in QEMU, 7.7 s before). A granule with nothing before it still goes through all of them, and each byte is looked up by itself.
- NEos also gives modules outside the system 1,024 pages together. Here they are fenced, and run nothing.

## NB's interpreter

It is in three crates. `words/` has the words that make a number of numbers, `steps/` what every other word does, and `machine/` strings
the steps together. The bytecode can be anything, also broken or hostile: no proof relies on a checker.

| In words | Where it is proven |
|---|---|
| Whatever the bytecode, no other module's memory changes, and none gets anything | `machine/`, `run`: `apart` |
| Its own memory stays as it should be, and it never reads or writes outside of its stack, locals, globals and blocks | `run`: `sound`, `room`, `long`, and the bounds that the prover asks of each access |
| It calls out only for a function that it was given, with that function's numbers on the stack. The machine can't make the call itself: it gives it to the kernel, as `Exit::Out` | `run`: `out` |
| It ends: `run` takes at most the steps that it is given | `run`: `steps`, and it is total |
| Each word does what NB's dictionary says: 23 for two whole numbers, 17 for `f32`, and `eqz` | `words/`: `specs.answer`, `specs.RealAnswer` |
| So do the stack, locals, globals, `select`, `load` and `store` in all sizes, blocks, loops and jumps | `steps/`: `specs.effect`, `load`, `store`, `specs.Turned` |

**Not proven:**

- That `machine/` as a whole gives the right answer, as opposed to a safe one: that it picks the right step each time, passes the right
  numbers to a function, and that `link` finds the right `end` and `else`. The comparison below tests that.
- That the kernel handles `Exit::Out` through `route/` alone. The decision is proven (below); the loop around it isn't written yet.
- Which NaN a word for `f32` gives. As in NEos, that is up to the processor.

**Compared with NEos's own interpreter:**

- Each of the 41 number words, from NB text, on 6,304 pairs of values: the same (`reference/words.c`, `words.rt`).
- NEos's 319 modules, with made-up answers to their calls out (`reference/modules.c`, `modules.rt`): 15,807 runs, each from the start, of
  up to 20,000 steps. All functions of 305 modules, and a sample of those of the 14 largest. The same end, answer, number of steps,
  memory and globals in each. The interpreter is NEos's of 2026-12-23 (9a831bbd), as its shipped kernel (exo, four cores) has it.
- The same with bytes of the bytecode changed at random: 2,877 runs, the same, down to the kind of error.
- `reference/edges.nb` has two cases that such runs hardly reach: asking outside with a full stack, and a call with too few numbers. NEos's
  prover found both in its interpreter on 2026-12-23. Ours took the numbers of the caller's caller too, and didn't check for room before
  it asked. Both are now in the contracts. Neither let a module reach another's memory.

## The parser and bytecode maker

`parse/` turns NB text into an `NBW1` module, as NEos's `nb_parse` and `nb_emit_bytecode` do together. `build` goes through the text
twice, keeps no tree and uses no heap: every table is the caller's. `literal/` reads the numbers.

| In words | Where it is proven |
|---|---|
| On any bytes at all, every function ends, and reads and writes only inside what it was given | Both crates are total, with every index and sum checked |
| A text with two functions of one name: the one that `twice` names has the name of an earlier one, and when it names none, all differ. That `build` asks `twice` is not part of a contract | `twice`: `found`, `none` |
| A table or the room that is full gives a refusal with the line and the reason | `Refused`, `Why` |
| What it gives is at least 8 bytes, lies in the room, and begins and ends with the marks of an `NBW1` file | `build`: `inside`, `mark` |

**Compared with NEos** (`reference/parses.c` runs NEos's own code, unchanged, and `reference/parses.rt` ours): the same yes or no and
the same bytes on all 580 `.nb` files, on 85,000 damaged copies of them, and on 950,000 made-up texts and damaged copies of those.
Numbers were compared with `strtoll`, `atol` and `strtof` on 254,707 cases. No case differed. That was before `build` refused two
functions of one name. NEos has that rule in its checker, not in its parser, so `parses.c` asks it too now. With it, 76,809 cases (the
299 modules of the card of 2026-12-28, made-up texts, and damaged copies of both) came out the same; 130 of them had two functions of
one name.

`python3 parse/faults.py` plants 32 faults that are refused. Three more pass, and are listed there to show what the proof doesn't reach:
a number with its bytes in the wrong order, a negative real that loses its sign, and a line whose last words are left out in silence. Only the comparison finds those.

**Not proven:**

- That the bytes mean what the text says, and that `literal/` gives what C's `strtof` gives. Both are compared only.
- The rest of what the reader checks: the counts, the functions' places, the call sites. The reader checks them again at loading.
- That jumps are linked.

**Unlike NEos:** the tables are fixed and the caller's, so a text can be refused for being too large, or for a line of more
than 16,384 words. (Until 2026-12-31 what came after a line's 64th word was left out, as in NEos until 2026-12-29.) It stops at the first error,
where NEos lists them all. The checker isn't part of it.

**Two kinds of text build here as in NEos, and the proven reader then refuses the module:** a negative `// memory:`, and an `extern`
with more than 32 numbers.

## The queue between cores

`queue/` is the ring that carries calls from one core to another, as NEos's `qpush` and `qpop`: 512 entries, two counters that run
free and wrap at 2^32, several writers under a lock and one reader. `put` is the writer's step and `take` the reader's. They get the
counters as plain numbers, and the glue around them loads and stores those.

| In words | Where it is proven |
|---|---|
| A writer changes one entry, and a refusal changes nothing. The reader changes nothing | `put`: `put`, `full`. `take`: `entry`, `nothing` |
| What waits stays in order: a put adds at the end, and a take gives the first in line | `kept` of each, against the list `specs.inside` |
| That holds too when the other side has moved on since this side looked | `kept`, for any head or tail in `specs.Behind`, `specs.Ahead` |
| Full and empty are told apart, and an old view errs only to the safe side | `empty_is_equal`, `full_is_not_empty`, `full_was_full`, `room_stays`, `entry_stays` |
| For any order of the six small moves of one writer and one reader, what was put is what was taken and then what waits, and at most 512 wait | `in_order`, over the model `specs.World` |

`python3 queue/faults.py` plants 77 faults, and each is refused. `queue/stress.sh` runs the translated C under threads, on x86-64, on
ARM64 and under the thread sanitizer. `pi/cores/test.sh` boots four cores in QEMU's Pi 3B: core 1 puts 100,000 and core 2 takes them
with no lock, then three cores put 300,000 under the lock.

**Not proven:**

- The hardware's memory model. The model takes it that loads and stores happen in one order for all cores.
- The atomic loads and stores, the barriers, and the lock that keeps writers apart. Those are in C, copied from NEos.
- That the model's moves are what `put` and `take` do. They use the same expressions, and no theorem ties them.
- That a put or a take ever succeeds, and the waiting with `wfe` and `sev`.
- The image runs with the MMU and caches off. ARM doesn't promise that the lock's instructions work on such memory, so it may fail on
  a real Pi. QEMU also orders memory more strictly than a Cortex-A53.

**Not built yet:** the table of requests and its states, posted calls, which module runs on which core, and the loop's use of the
queue. The pool of frames in `memory/` is shared, so it needs a lock or a pool for each core.

**Unlike NEos:** an entry is a number and not a pointer. The reader is proven to need no lock against a writer; the image takes it
all the same, as NEos does.

## Loading modules

`load/` reads each module's built bytes, gives it its place in every pool, turns the names in its calls into numbers, and offers its
functions by name. The loop asks for much of its tables, and this is what makes them so.

| In words | Where it is proven |
|---|---|
| Any built bytes are taken or refused, in bounds, and a full pool is refused | `begin`, `add`, `offer_all`, `name_calls`, `link`, `place_data` are total |
| After any list of files, the tables are what the loop asks for. No two modules share memory maps or globals | `load_all`: `shelf`, `index`, `sound`; `run_first` calls `whole::start` and `whole::drive` with them |
| A call in the bytes became a function of the same module with that name, or a place in that module's own list, with that name | `patched`, `only` |
| A name that two modules offer goes nowhere | `goes_to`: `several` |
| Each global begins with the 4 bytes that the module's file gives it | `add`: `values`, `theirs` |
| Each piece of data is in the module's own memory at its address, and no other module's memory changed | `place_data`: `data`, `others`; `load_all`: `filled` |
| Exactly the exported functions are offered, with their name, number, parameters and result | `offer_all`: `exports` |

`python3 load/faults.py` plants 163 faults. 156 are refused. 7 pass, and the file lists them: they are what is not proven here.
`reference/loads.sh` compares the tables with those of the C that did this before.

**While the system runs,** `load_new` puts in one more module, and `take_out` takes one out:

| In words | Where it is proven |
|---|---|
| The tables stay as the loop asks for, with every call that is open | `load_new`, `take_out`: `shelf`, `index`, `sound`, `held` |
| Only an idle module goes, and never the native one. If it can't go, nothing changed | `take_out`: `idle`, `refused` |
| Nothing that is offered afterwards is the removed module's, and it holds no memory | `take_out`: `nothing`, `freed` |
| What the other modules offer keeps its number and its owner, and they keep their memory | `others`, `wanted`, `theirs`, `there` |
| The new module's calls and data are what its file says | `load_new`: `patched`, `filled` |
| A name that nobody offered goes to the module that comes with it, unless a call to the old function is open | `offer_new` is proven to keep the tables right. That the name then goes there is tested |

A removed module's room comes back when nothing after it is left, since open calls point into the tables and nothing is moved.
Names are never forgotten. **Tested, not proven:** that a module that couldn't be loaded leaves nothing behind.

**Not proven:** the C that calls these (`pi/screen/load.c`, `source.c`), the index among them; the globals' first values as one
sentence about all modules at the end; that a patched call never lies inside a piece of data; which numbers are texts.

**Unlike NEos:** a module whose call sites overlap or are out of order is left out.

## Footers, data blocks and input

What comes from outside is a module's text, keys and the pointer. `footer/` reads and sets a module's footer (cas10) and header
(cas9), `blocks/` its data blocks, and `input/` holds the queues of keys and pointer events. All are total and in bounds.

| In words | Where it is proven |
|---|---|
| A footer value is a line of that module's own footer, or was set for that module and key | `footer::current`, `read` |
| A set changes only that module's key. A default never replaces a value | `change`: `elsewhere`; `give_default`: `kept` |
| **The hardware that a module may touch is exactly what its footer writes** (the first 16 `mmio` numbers, 12 of `dma_regs`, 8 tags) | `grants`, against `specs.Granted` |
| A block's bytes are that block's. A write changes only that block | `blocks::read`, `size`, `write`: `done`, `elsewhere` |
| A module that goes leaves no written block, and the others' stay | `blocks::forget`: `none`, `others` |
| Keys and events come out in order, once. A full queue refuses | `input` |

`faults.py` of each: 58 of 58, 54 of 54 and 39 of 41 are refused. The two that pass are which arrow key a sequence means, and the wait
after ESC: these are compared with NEos's C and not proven. `reference/footers.sh` and `inputs.sh` compare.

**Not proven:** that `nth` lists all keys in order; that the C passes the right module's text; the two caches in C (`usb.c` keeps the
grants, `files.c` where a block was found).

No key is locked: a system module may change any, as in NEos.

## The desktop on screen

`pi/screen/` is an image for the Pi 3B in which 28 of NEos's modules, unchanged, draw their desktop on this kernel: wallpaper, icons,
taskbar, and windows for the clock, sysinfo, terminal and todo. Every pixel comes from a module's own drawing call, through the
proven loop. `pi/screen/test.sh` boots it in QEMU and checks the picture; `shots/` has the pictures.

**All of that folder is unproven glue**, and much is a stand-in: services that aren't there yet answer
"none" and are counted on the serial line. A program typed in NEos's IDE is compiled, loaded, shown and unloaded while the desktop runs. Its `README.md` lists what is real and what is a stub, and what the
proven crates can't do yet for real modules. The loading of modules, the footers and data blocks, and the queues of keys and
pointer events are proven crates since: see "Loading modules" and "Footers, data blocks and input".

## On ARM

Rattle only makes x86-64 code, so the crates go to the Pi through C: `arm/mir2c.py` turns the compiler's MIR into one C file, and
gcc makes ARM64 of it. It refuses whatever it doesn't know, and names the function.

- `arm/test.sh`: the same output from Rattle's own build, the C on x86-64 and the C on ARM64 under `qemu-aarch64`, for the number
  words, the clamps, the bridge, the registry and 47,772 runs of the interpreter.
- `pi/rattle/test.sh`: an image for the Pi 3B+ in `qemu-system-aarch64 -M raspi3b`. On the serial line: two modules register, a call
  is refused while they are fenced, only the person's yes trusts them, one runs as NB bytecode and calls `times(6, 7)` by name, the
  kernel routes it, the other answers 42, and the call is closed.

**None of this is proven.** The proofs are about the Rattle source. Between them and the processor stand the compiler up to MIR,
`mir2c.py` with `rt.h`, gcc, and the start-up code. What says that they agree is the comparison of outputs. A NaN has other bits on
ARM64 than on x86-64 (13 of the 47,772 runs show it). The image runs on one core, without interrupts or the MMU, and not yet on a
real Pi.

`pi/loop/test.sh` boots a second image, which runs the proven loop `whole/` itself: modules that call each other by name and back, a
clamp refusal, a fenced caller, a trap, 33 deep and a native function, with the same text on the serial line as on x86-64.

### Without C

[`arm64/`](arm64/README.md) takes the same crates to the Pi 3B+ directly, with no C and no gcc: `ROUTE=direct pi/loop/build.sh` and
`ROUTE=direct pi/screen/build.sh`. It is Rattle's own bootstrap backend, with an ARM64 stage in place of its x86-64 one. It comes in
pieces: a core of 34 instruction forms, and 13 for f32. What is missing is refused by name.

It gives the same output as the C route in every comparison, but is 3 to 8 times slower in QEMU, since every value goes back to memory. The
desktop runs on it. The `usb` test passes only if clicks come at a slower pace, so the C route stays the default. **It isn't proven yet,**
and its README lists what a proof needs.

## The loop

`whole/` is the kernel's main loop. It runs a module's function in the interpreter, and each time the module calls a function by
name it asks `call::ask`, runs the provider, and brings the answer back. It doesn't call itself: the calls that are open are a list,
and they share one stack, as on a processor.

Texts and buffers go across through `bridge/`. Once the call may go, the loop copies what the caller's numbers point at into the
provider's bridge, and puts the addresses there in place of the numbers. When the provider is done, it copies room for answers back
to the caller. A module's bridge starts again from its base when no call into that module is open.

| In words | Where it is proven |
|---|---|
| Every function that is running is the first one, given to `start`, or was reached through the gate for exactly that function, with its call open in `route/` | `Linked`, which `start`, `turn`, `resume` and `drive` all keep |
| In one turn, memory changes in at most two modules: the one that runs, and the other end of a call that begins or ends in that turn. All others keep their pages, map, bytes and globals | `turn`: `untouched`, `globals` |
| In that other module, a byte changes only inside its own bridge, or inside the room that the call's own arguments cover in the caller | `turn`: `untouched` |
| What an open call placed in a bridge lies between the bridge's base and its free mark, and a module with no open call has the mark at the base | `Carrying`, kept by `turn` and `drive` |
| Every module's memory stays as it should be | `AllSound`, kept by `turn` and `drive` |
| The calls that are open stay inside their part of the shared stack, and don't overlap | `Fit` |
| A waiting caller's open blocks stay as they were while the provider runs | `turn`: `blocks` |
| The interpreter's frame for a call is the function that the loop noted | `Fine`, from `machine::enter` and `run` |
| When it ends, with a result, a trap or a refusal, no call is left open | `ended` |
| It ends: `drive` takes at most the steps that it is given | `drive` is total, `steps` |

**A kernel service can call into a module.** `call_in` begins the function above the service, on the same stack, through the same
routing and clamps (`yes`, `no`, `others`, `above`). What an outer call put into a bridge stays where it was (`carrying`, `moved`).
When the inner call is done, trapped or refused, the service goes on (`answered`, `fall`).

**A module can wait.** A call to one that isn't ready gives `Wake(module)`, with nothing opened or counted (`wake`). The glue starts
the module, and the next turn asks again.

**A program that runs too long can be stopped.** `give_up` leaves nothing open and every bridge's mark at its base (`all`).

`python3 whole/faults.py` plants 112 faults, and each is refused. It runs (`reference/whole.rt`, with the output expected in
`whole.txt`): A calls B, which calls back into A; a clamp refusal; a fenced caller; a trap in the provider; 33 deep; a native function;
a text handed over; room that the provider fills; a text outside the caller's memory; a call with texts inside a call with texts; a
full bridge.

**Not proven:**

- That the room given back to is what the caller itself named. That holds when the texts are collected, and isn't carried to the turn
  in which the answer is copied back.
- That a call inside a call leaves the outer call's bytes in the bridge alone, as one sentence. The ranges are proven apart.
- Whoever calls `start` has to have every bridge's mark at its base. `start` doesn't say so.
- That a module without a bridge gets pointers to nowhere and its call goes on. It does so, and no clause says it.
- Separation is stated for each turn, and not yet as one sentence about a whole `drive`.
- Inside one module, that an outer function's blocks survive its inner calls.
- Which modules wait, and the waking itself: that is C (`pi/screen/main.c`, `run.c`).
- That a number which `call_in` marks as a text points at the right place.

**Unlike NEos:**

- A caller that is fenced, too deep or asks for a name that nobody has stops with the reason, where NEos traps it. A result that the
  provider didn't give reads as 0.
- Which arguments are texts or buffers is in the kernel's table for the function, not on the caller's line.
- The copy is made after the gate said that the call may go, where NEos copies first. So a call that the bridge refuses has been
  counted against the caller's budget.
- **A full bridge refuses.** A call whose bytes don't fit above what the open calls placed gets -1. NEos starts again from the base,
  over the first call's bytes. The proof needs this one.
- Calls inside one module and calls to a native module aren't bridged, as in NEos.

## The reader of built modules

`built/` reads an `NBW1` file, which is a module as NEos's bytecode maker writes it. It copies nothing and uses no heap: what it gives
are places in the input.

| In words | Where it is proven |
|---|---|
| Any bytes at all give a description or a refusal. It always ends, and never reads outside the input | `read` is total, has no `requires`, and each index is a goal |
| In a description, every name, type list, piece of code, call site, global and data piece lies inside the input, and each count fits its table | `read`: `within` |
| A call site lies inside its own function's code | `Within.funcs_ok` |
| What `lay` makes of the functions is what `machine::run` asks of a program | `lay`: `machine` |

`python3 built/faults.py` plants 53 faults, and each is refused.

**Not proven:** that the numbers it gives are the ones at the right places (two fields swapped would pass), and that every well-formed
file is read. The comparison covers both: on 578 of NEos's modules built with NEos's own tools, and 71,094 whole and damaged files in
all, `built/` and NEos's `nb_bytecode_read` say the same, down to the contents (`reference/built.c`, `built.rt`). Turning a call
site's name into a number isn't written.

**Unlike NEos:** no copies, so the input has to stay; the caller gives the tables; a file over 2 GB is refused.

## The hardware check

`hardware/` decides what a driver module may do to the machine. It only decides: Rattle can't touch a register, so a small assembly
function will do the write that `write` orders.

| In words | Where it is proven |
|---|---|
| A module reads and writes only whole registers inside the ranges of its footer's `mmio` | `is_given`, and `write`: `given` |
| It asks the firmware only for the tags of its `fw_tags` | `firmware` |
| A register that holds a transfer's address gets the area's base plus a place inside the area. The module never gives an address | `write`: `pointed` |
| The whole transfer stays inside the module's own area, start and length, whichever of the two registers is written last | `write`: `whole`, `kept`, and `the_transfer_is_in_the_area` |
| Which registers hold addresses is the kernel's list, whatever the driver's footer says | `write`, `is_held` |
| A pair of registers has one owner, and is set to an empty transfer before its owner runs | `take`, `first`, `release` |
| A refusal changes nothing, and happens only for its reason | `write`: `refused`, `not_given`, `no_place`, `no_transfer` |

`python3 hardware/faults.py` plants 45 faults, and each is refused. For 7 of them the refusal is only that the proof no longer fits
the code, which is weaker.

**Compared with NEos** (`reference/hardwares.*`, its functions copied unchanged): 150,600 calls for 600 made-up drivers. 138,571 the
same, also in the value written. 8,032 differ because the kernel's list has a register that the footer leaves out, and 3,997 because
the transfer would leave the area. None differ for another reason.

**Unlike NEos,** which lets the footer's `dma_regs` alone say where addresses go, checks only a transfer's start, and never resets a
controller's address registers: the three rows above that say otherwise.

**Not proven:** that the kernel's list is complete and its masks are right (the list itself isn't written: it has to come from the
controllers' data sheets), that the caller does exactly the writes ordered, and that a controller moves no more bytes than its length
register says. A controller that takes addresses from blocks in memory can't be covered this way, and mustn't be given to a module.

## Routing a call

A module calls a function by its name. It never names the module that provides it, and never learns which one did. `route/` decides
where the call goes, in NEos's order: lookup, state, number of numbers, clamp, depth.

| In words | Where it is proven |
|---|---|
| A call goes only to a function with that name whose module is on the caller's own domain, and only if exactly one such function exists. A fenced caller reaches nothing | `route`: `to`, with `Granted.reaches` and `Granted.only` |
| The provider is ready, and the function takes as many numbers as the caller gives | `Granted.ready`, `Granted.args` |
| The caller's own clamp lets the call go: its budget for this second, no write to another module's file from `Own` up, and only listed functions for `Hard`. The call is counted for the caller and nobody else | `Granted.clamp`, `route`: `counted`, `others` |
| A call becomes open only in `send`, after all of the above, and at most 32 are open | `send`: `to`, `no` |
| `finish` closes the call that was opened last, and nothing if none is open | `finish` |
| A module with a part in an open call isn't taken out | `remove`: `gone`, `stays` |
| A fenced module comes onto the system's domain only when the caller says that the person's own key or tap is being handled | `trust` |

**Not proven, and not written:**

- Who sets `is_person` for `trust`. In NEos that is the mark kept in `host_sys.c`.
- A second core. NEos sends a call to the provider's core through a queue.

**Unlike NEos:** a function shared with another domain (`kernel_share`) and relay modules aren't here yet. NEos also holds a module
outside the system's domain to 1,000 calls a second; here such a module is fenced, and reaches nothing. Like NEos, only a call that
goes is counted.

## Order of work

1. The call gate and domains.
2. The registry ✅, the bridge ✅, a module's memory ✅, NB's interpreter ✅, and the queues, still without hardware.
3. A thin layer for the Pi that boots and calls the proven core.

[The architecture](ARCHITECTURE.md) is what we follow, and [the plan](PLAN.md) has the steps, commands and checks.

## Reference

`reference/gate_core.h` is copied unchanged from NEos (`neos-os-`, commit 7bb88b4), which is under MIT or Apache-2.0.
`reference/answers.c` prints its answers for 1,008 cases of `gate_visible` and `gate_share`, and checks them against rules N, D and F
and part of S, restated separately. `answers.txt` is its output.

```sh
cc -O2 reference/answers.c -o /tmp/answers && /tmp/answers | cmp - reference/answers.txt
```
