# Plan for when the compiler is built

Written on 2026-12-22, during stage 1 of the bootstrap. It follows [the architecture](ARCHITECTURE.md). Commands start in `rattle/` unless they say otherwise.

**In short:** start when stage 2 ends, not stage 5. Save the compiler, prove one known program, then prove the first rule of the
call gate. The C route puts that on the Pi first. A small ARM64 generator then replaces the C, and is proved last, so that the
proof can reach the ARM instructions.

| Marked | Means |
|---|---|
| ✅ | Tried on this machine, or read in the code |
| ❓ | Expected, but it needs the compiler to check |

## Step 0. Know when to start

| Stage | What it leaves | Use it? |
|---|---|---|
| 1 | A slow compiler with no prover | No |
| **2** | **`build/stage2/rattle`, the whole compiler with its prover** | **Yes, start here** |
| 3 | The same, faster | Not needed |
| 4 and 5 | The optimized compiler, built twice. They have to match. | Yes, switch to `build/rattle` |

Stage 2 is done when `build/bootstrap.log` says `Stage 3`. Never run `./bootstrap.sh` again without need: it deletes every stage first. ✅

**Memory:** this machine has 15 GiB and 4 cores. One proof step of the library can take 7.9 GB (`bazel/proofs.bzl`), so don't run it
beside a stage that needs as much. If memory is short, the bootstrap goes first.

## Step 1. Save the compiler

The machine is temporary, so this comes before anything else.

1. Record the commit and `sha256sum build/stage2/rattle`.
2. Copy the file out of the machine.
3. Copy it to `build/rattle`, where the build rules look for it. The bootstrap replaces that copy when it ends.

If the machine is lost later, `./bootstrap.sh build/rattle` starts from the saved file. The README gives 45 minutes for that on
12 cores. The saved compiler is then trusted, and isn't rebuilt from nothing.

4. **Put it in this fork for the pipeline worker, who is waiting for it.** Include the library built without proofs, so that
   `rattle build --unproved` works there without Bazel. GitHub takes files up to 100 MB, so compress it, and use a release or a branch of
   its own, never `main`. Add the commit, the checksums, `LICENSE`, `NOTICE` and the licenses of what it links. Say that it is
   unofficial, comes from stage 2, and that no theorem covers it. Stage 5's replaces it later.

**Done when** the saved copy has the same checksum, and a fresh clone can build and run `operations` with what is in the fork.

✅ **Done on 2026-12-22.** It is on the branch `compiler`, and `rattle/tools/prebuilt/rattle.sh` fetches and runs it. The library builds from
source in about a second, so it isn't included. The finished build (stage 5, equal to stage 4)
replaced stage 2's the same day. The whole bootstrap took 6 hours and 4 minutes on 4 cores.

## Step 2. Set up Bazel

Proofs run through Bazel 9.3.1. Its usual hosts are blocked here, but GitHub has the official files. ✅ The checksum matched,
and all the rules loaded for `separate/a`, `operations` and `std`.

```sh
V=https://github.com/bazelbuild/bazel/releases/download/9.3.1/bazel-9.3.1-linux-x86_64
curl -fLO $V && curl -fLO $V.sha256 && sha256sum -c bazel-9.3.1-linux-x86_64.sha256
```

Install it as `bazel`. Then put this in `rattle/user.bazelrc`, which git ignores:

```
common --registry=https://raw.githubusercontent.com/bazelbuild/bazel-central-registry/main
common --lockfile_mode=off
```

**Done when** `bazel build --output_groups=code //library/{core,os,access,heap,global,alloc,std}` exits with 0. ❓

## Step 3. Prove something known, then break it

1. `bazel build //tests/programs/operations`, then run `bazel-bin/tests/programs/operations/operations`. It has to exit with 7.
2. In a copy, change the 7 in the code to 8 and leave the contract. **The build has to refuse it.**

The first proof also checks the logic and `core`. The README gives about 5 minutes for the logic and whole library on 12 cores.

**Done when** the good one passes and the broken one fails. If the broken one passes, stop: nothing after this would mean anything.

✅ **Done on 2026-12-22.** `operations` was proved in 5 minutes 51 seconds, with the logic and `core`, and exits with 7. After that, a copy
takes 3 seconds. These were refused: 8 in the code; 8 in the code and in the proof; 8 in the promise. A renamed copy with no change passed.
The proof of `core` took about 6.5 GB. Use `--jobs=3` on 4 cores.

## Step 4. Prove the call gate

Make `kernel/` a Bazel module of its own, with a crate `gate` that needs only `core`. ✅ A trial module like this loads.

```
kernel/MODULE.bazel          bazel_dep(name = "rattle"), and local_path_override with path = "../rattle"
kernel/gate/BUILD.bazel      rattle_library(name = "gate")
kernel/gate/src/lib.rt       the code, with contracts
kernel/gate/specs/Lib.antt   the rules
kernel/gate/proofs/Lib.antt  the proofs
```

While editing, run `bazel run //gate:gate.dev` in `kernel/`. Only `bazel build //gate` counts as proved.

**Changed on 2026-12-22, by the person's rule:** a module looks names up in its own domain only, and nothing is shared. So `find` does the
work of `visible`, `share` and the old `find`, and rules N, D, F, S and P become the ones in [the README](README.md#the-gates-rules).
✅ That part is proven, and `break.py` breaks it in 18 ways, all refused.
`admit`, `enter` and `leave` are proven
too, in `clamp/`. The guard module still decides the clamps. `is_fresh` isn't needed while the system's domain is the only one. The order
below is the old one.

### Order

| # | Rules | Function | Why in this order |
|---|---|---|---|
| 1 | N, F | `visible` | No loop except the search of the list |
| 2 | D | `visible` | Needs a loop invariant for that search |
| 3 | S | `share` | Changes state, and needs "the list has at most 8" to stay true |
| 4 | K | `enter`, `leave` | Small. The most depth is 32. |
| 5 | R | `is_fresh` | Takes the domains in use as a list, and not a callback as the C does |
| 6 | C | `admit` | Hardest, for the reasons below |
| 7 | P | `find` | Turns a name into its module: the caller's own domain first, then what it may see. It has to say so if several match. |

State each rule as its own clause. A contract that only repeats the code proves nothing useful.

### What reading the C for this plan turned up

- **N needs an assumption.** `gate_visible` tests "is the caller the system?" before "is the caller nobody?". If the system's
  domain were 0, a module in domain 0 would reach system functions. So the contract has to require that it isn't 0, and the kernel
  has to keep that true.
- **C is weaker than our README says.** The budget counts calls in each second of the clock. A burst at the end of one second and
  another at the start of the next can put nearly twice the budget into one second's length. Either claim "in each second of
  the clock", or change the design.
- **C isn't enforced by `gate_rate` alone.** It checks, and its caller counts afterwards. In Rattle one function should do both, so
  that no caller can forget.
- **C needs a clock that never goes back,** since the buckets are emptied when it does.

These are about the reference and our wording. They aren't known faults in NEos, whose callers may already prevent them.

### Checks beside the proof

- Run the Rattle version on the 1,008 cases, and compare with `reference/answers.txt`.
- For each rule, break the code on purpose and see the build refuse it.

**Done when** `bazel build //gate` exits with 0 with no `unproved`, `axioms` or `proved = False`, and both checks pass.

## Step 5. Look for compiler bugs

The front end is trusted and has known miscompilations, so our proofs are only as good as it is. This can run beside step 4.

```sh
R="--rattle build/rattle --library bazel-bin/library"
tools/rustc-compare/compare.py sample $R
tools/rustc-compare/compare.py fuzz 1 20 --topics pair,numbers,order --findings build/findings $R
```

Run `sample` first and fix the harness until it passes, since it has only run with a stand-in. ❓ Then widen to `--topics all`. Read
each finding by hand against the known bugs before calling it new.

**Done when** the sample passes and every finding of the first 20 seeds is explained.

## Step 6. Rattle to C to ARM64

1. **Count first.** Write a small tool that reads the compiler's MIR files, follows `main`, and lists the operations it reaches. Run it
   on `operations`, `hello` and `first_programs`. It replaces our estimate of about 108 of 143 operations with a real number.
2. **Decide how the kernel gets in.** A kernel has no Rattle `main`, so the tool also has to start from a list of functions.
3. **First program.** `operations` through C returns 7 on x86-64, then in `qemu-aarch64 -cpu cortex-a53`.
4. **The gate through C.** All 1,008 answers match on both.
5. **Grow it.** 27 programs without `std`, then 85, then 103. The kernel needs only the first group. These counts are upper estimates.

| Choice | Why |
|---|---|
| `-mcpu=cortex-a53 -mno-outline-atomics` | The Pi 3B+ is ARMv8.0, with no LSE atomics |
| `-ffp-contract=off` | ✅ Without it, ARM64 gave another float result than x86 |
| `-mfix-cortex-a53-835769 -mfix-cortex-a53-843419` | The chip's known faults |
| `__ATOMIC_SEQ_CST` everywhere at first | x86's plain loads aren't enough on ARM |
| Refuse any operation it doesn't know | A build error is better than wrong code |

**Done when** the gate, compiled for the Cortex-A53, gives all 1,008 answers.

## The pipeline worker: Rattle to NB

Another session translates Rattle to `.nb` in the `pipeline-` repository (`TODO.md`, section T). Then modules can be written in Rattle
too, and run on this kernel. **It is separate work, by the person's decision:** they write their own MIR reader, and the kernel side uses the
`.nb` modules that they make. Both use `operations` and the 1,008 gate cases as their first programs.

A proof about the MIR doesn't cover the `.nb` file. The translation is trusted, as our C route is. The kernel's isolation doesn't rest on
it, since the kernel checks and interprets any `.nb` alike.

Answers to what that plan left open, from reading the code:

| Question | Answer |
|---|---|
| Do `Cond` and `Switch` count as levels for `Exit`? | **No.** Only `Block` and `Loop` do (`logic/semantics/denotation/src/Denotation.antt`, `run_statement`). NB's `if` does count, so a `jump` has to add 1 for each `if` that it leaves. |
| Which command writes the MIR? | Not `rattle build --mir`, which is refused. `rattle mir ROOT` writes one crate's, and needs no proof. `rattle verdict --mir` writes the whole program that a verdict covers, so it needs the proofs. |
| Can a program outside use the compiler's own reader? | It should. ✅ The build rules accept it with `@rattle//compiler/backend/bodies:mir_library` and `@rattle//compiler/encoding`. ❓ Not compiled yet. `compiler/cli/rattle/src/interpret.rt` shows how to read the files. |
| How do 64-bit values fit NB's 32-bit words? | As two halves, through the modules that exist: `i64.nb` and `f64.nb`. C with 64-bit addresses already went through that way and gave the right answers. A 32-bit `usize` would be faster, but needs a change to Rattle's compiler, so it can wait. |

## Step 7. The rest of the core, without hardware

The goal is isolation: **no module reaches another's memory, or a call that its domain forbids.** The gate gives only the second half.
Do these in order, each with NEos's own rules from [the architecture](ARCHITECTURE.md#rules-that-already-exist):

| # | Part | To prove |
|---|---|---|
| 1 | ✅ The registry: modules come, go and are trusted | One invariant for the whole state. A busy module isn't removed. Only the person's key or tap moves a fenced one. |
| 2 | ✅ The bridge, which copies arguments and results | W, L, Z, O, B, F |
| 3 | ✅ A module's memory | M1 to M5, and that no module can change another's |
| 4 | ✅ NB's interpreter (`words/`, `steps/`, `machine/`) | **Any bytecode at all,** also broken or hostile, touches only its module's memory, and leaves it only through the gate |
| 5a | ✅ Routing (`route/`): a module calls a function by name, and the kernel decides where it goes | The module never names or learns the provider. A call opens only after `find` and `admit`, and `trust` only for the person |
| 5b | ✅ One call (`call/`): the interpreter's request goes to `send`, and the answer comes back onto the caller's stack | A refused caller finds -1 and goes on. Nothing else opens a call |
| 5c | ✅ The loop (`whole/`): run the provider between the two, without recursion | A module's function starts only as the first call or after `ask` said so. No module's memory changes while another runs, but for the bridge of a call that begins or ends. Texts and buffers go across |
| 6 | ✅ The reader of built modules (`NBW1`, `built/`) | Any bytes at all give a module within its limits, or nothing |
| 7 | ✅ The hardware check (`hardware/`) | A module reaches only the registers that it was given, and a controller only that module's transfer area |
| 8 | ✅ The parser and bytecode maker (`parse/`, `literal/`), used for what is loaded while the system runs | Any text at all gives a module or an error. What they make needs no trust, since part 4 takes any bytecode. |
| 9 | Placement and queues between cores. ✅ the ring (`queue/`), in order under any interleaving of one writer and one reader; requests and placement to come | A queued call runs once, for the caller who made it, and no call is lost. NEos ships with four cores on, so this has to come before we can replace it. |

**Why the reader comes before the parser:** it is much smaller, and NEos's own tools on a PC can make the bytes. So real modules can run on the
proven parts early. Only the finished kernel needs the parser.

There is no preemptive scheduler to prove, since NEos is event driven. Nothing here may add a timer or a sweep.

**The important claim is that nothing goes around the gate.** Step 4 proves that the gate answers rightly. It doesn't prove that the
kernel always asks. So the jump into a module should need a value that only the gate can make, for that call alone. Part 4 closes the
other way around it, which is a module that writes where it shouldn't.

64-bit whole numbers and doubles are the work of modules (`i64.nb`, `f64.nb`), so the interpreter needs only NB's own words. Part 4 is the largest. NEos's parser, bytecode maker and interpreter are about 126 KB of C source. They stay in the kernel, as decided there on 2026-12-16 ("What the kernel needs to boot should stay in"), and have to be written in Rattle. The checker is the module `checker.nb` and stays one, so the proof can't rely on it. The native compiler stays out.

**Done when** a small `.nb` module, checked and interpreted by Rattle code, calls a function that the kernel routes to another module, and the isolation claim is
proved for every module.

**The IDE's RUN, STOP and SAVE work in QEMU** (`pi/screen/`). Proven: making the bytes, and putting a module into and taking it out of
the running tables. Tested only: the C between these and the modules. NEos's Opcode
compiler, a module, makes the NB of an Opcode program on it. Open: SAVE to a card.

## Step 8. Boot on the Pi 3B+

| Part | Language | Proven? |
|---|---|---|
| Entry, dropping from EL2 to EL1, exception vectors | Assembly | No |
| UART, clock, page tables, SD card, first screen | C at first | No |
| Reads and writes of hardware registers | Tiny functions in assembly | No. What may be reached is part 7 of step 7. |
| Decisions | Rattle, through C | Up to the MIR |

1. Boot in QEMU's `raspi3b` machine, and run the 1,008 cases. ✅ [`pi/`](pi/README.md) does this, with the C gate for now.
2. Do the same on the board. This doesn't need the compiler, so it can be done at any time.
3. Write the image to an SD card, **which has to be done by hand**. It needs a Pi 3B+ and a card. A 3.3 V
   USB serial cable helps, but the green light also shows the result. The Pi's own boot files stay out of this repository.
4. Swap in the gate from step 6, and run it again in QEMU and on the board.

**Done when** the board reports that all 1,008 cases pass with the gate from Rattle.

## Step 9. Rattle straight to ARM64, for the kernel only

**Built, in [`arm64/`](arm64/README.md), but for the run on the board.** It differs from the plan below: it is made of Rattle's own bootstrap
backend and not of the MIR reader, it has 47 instruction forms, and f32 is a piece of its own.

C gets us running, but then the C compiler has to be trusted. A generator for the kernel's subset removes it. It can be small, since
kernel code uses little of ARM64. This counts the kinds of instruction in NEos and in our boot test:

| Code | Kinds |
|---|---|
| All of the NEos image that is on its SD card, about 67,000 instructions | 147 |
| Its `kernel.c`, compiled alone with flags of our own | 65, of which 38 make up 99% |
| The call gate's checks in `pi/` | 29 |

1. **Fix the subset:** integers, structs, enums, arrays, branches, loops and calls. No floats, `std`, `dyn` or threads. Anything else is
   a build error.
2. **Write the generator** on the MIR reader of step 6. Aim for about 40 kinds of instruction, and plain code over fast code. A guess is
   2,000 to 4,000 lines. Step 6's count has to confirm it.
3. **Compare three ways:** the interpreter, the C route and this one, on the 1,008 cases and on random programs, in QEMU and on the board.

**Done when** the gate built this way passes on the board, and no test tells it from the C route.

## Step 10. Prove the ARM64 code

Rattle has a proof of the backend that step 9 uses, for x86-64. [`arm64/README.md`](arm64/README.md) says which parts of it can stay.

1. **Model the 40 or so instructions** in AnTT, from Arm's manual. Test the model against QEMU and the Pi with random inputs, since a
   wrong model would prove nothing.
2. **Prove one of these.** Choose after step 9, by trying both on `visible`:

| Way | For | Against |
|---|---|---|
| The generator is right for every program | Done once | The larger proof |
| Each build matches its MIR | Smaller, and the generator needn't be trusted. seL4 was done this way. | Each build needs its check to pass |

3. **State what is left:** the front end, the model, the assembly of step 8, the lock below and the hardware.

**Done when** a theorem says that the gate's ARM64 instructions do what its MIR says, and a wrong instruction makes it fail.

This is a serious proof project, and the least certain step. If it stalls, step 9 still works as tested code.

## WebAssembly: not needed

Decided by the person on 2026-12-24. The pipeline worker's route from Rattle's MIR straight to `.nb` works, so there is no need to go
through WebAssembly and `wasm2nb`.

## Atomics on the Pi 3B+

Rattle's logic has atomics. What it lacks is the load-exclusive and store-exclusive loop (`ldaxr`, `stxr`), which is the only way that
this chip has to change a value in one step. The newer single instructions came with ARMv8.1. Plain acquire loads and release
stores (`ldar`, `stlr`) are in ARMv8.0.

**NEos's core needs only one such operation:** the swap in `spin_lock`. The rest are loads and stores.

| Option | Works on the Pi | Proven | Effort |
|---|---|---|---|
| **A. One trusted lock,** a swap of about 4 instructions in assembly | Yes | No, but it is short enough to check by hand | Small |
| **B. Prove that one swap loop** | Yes | Yes, for that fixed loop | Medium to hard |
| C. One core decides, and the others send it requests | Yes | Can be | Small, but wrong for a trampoline |
| D. Teach Rattle the exclusive instructions in general | Yes | Yes | Large, and nothing here needs it |

**Start with A, and leave B for step 10.** The kernel is a trampoline: a call bounces through it on the caller's own core. C would send
each call to another core and back, so it is out.

A fits how NEos already works. `kernel_call_prep` takes one lock, decides, lets go of it while an app module's code runs, and takes it
again after. So only one core decides at a time, and the deciding code can be proved as plain code for one core. We trust that the lock
keeps the others out. The proof then has two duties:

- **The state's invariant holds each time the lock is let go,** also just before the module runs.
- **Nothing known before the module ran is assumed after it,** since other cores may have changed the state. What has to last, such as
  "this module isn't unloaded while it is busy", has to be in the invariant.

**One thing to decide:** a call for a module on another core waits in that core's queue. NEos checks who may call when it is queued. When
it runs, `run_request` checks again that the function exists, but not that the caller may still call it. If a share is taken back in
between, the call still runs. Our rule has to say which moment counts.

For B, the proof has to show that if the store succeeds, nobody else wrote in between. That the loop ever ends depends on the chip, so
claim only that it is right when it ends. B also needs ARM's memory order in the model of step 10, which is most of its work.

**The MMU and caches have to be on first,** on every core. Exclusives aren't guaranteed to work on memory with the caches off, which is
how `pi/` runs today. QEMU doesn't show this fault, so only the board can test it.

## Step 11. Release the compiler, if wanted

When stages 4 and 5 match, `build/rattle` could be a release on this fork, so that others can skip the bootstrap. It needs an
"unofficial" label, the commit, the checksum, `LICENSE`, `NOTICE` and the licenses of what it links, such as AnTT's crates and musl.

## To do later: promises in `.nb` modules

An `.nb` function can carry what it promises, as a comment that NB ignores. So neither NB, the interpreter nor the kernel changes:

```
export func i64_eqz -> i32
  // ensures result == (a == 0)
```

Modules are also made on the Pi, in the IDE, so the checking has to be a module too. The IDE would call it on SAVE.

- [ ] **Settle how a promise is written.** The person is thinking about this, so the open points below wait for them.
  Chosen on 2026-12-22, and built in `kernel/promises/`: **numbers that name the question,** as in `ensures 22 64 0 2`, which can also be
  written and read as words. There are four: `requires`, `ensures`, `keeps` and `shrinks`. Still to decide:
  - Whether the kernel's own rules get the same form. Rattle's proofs keep theirs either way.
  - It has to survive the IDE's compiling.
- [ ] **A module that tests** (a quick fuzz; it holds the list of questions, and asks each about the answer): it runs the function on many inputs, with the awkward ones first, and shows one that breaks the promise.
- [ ] **A module that proves small functions,** with a small solver. Find out first whether one in C goes through `c2nb.sh`.
- [ ] **Hard proofs on a PC,** kept with the module, so that the Pi only checks them.

To borrow from the person's `extra-ide` repository:

- [ ] **`hold`'s guest kernels as test cases for isolation.** They run guests as data, and stop one that writes outside its own part. The
  promise to prove is "a guest's write only ever changes that guest's own memory".
  It can be written now, as `ensures 100 8 0 1`, and is proved for one small function (`pm_guest_put`).
- [ ] **`hold`'s step-back view,** to show what went wrong when a promise breaks.

The result says "proved", "tested only" or "broken", and is tied to the file's checksum, so that an edit clears it.

✅ `kernel/promises/` proves code with `if`, blocks, loops, calls within a module, globals and memory on a PC, with the solver Z3. It can
read 3,716 of NEos's 14,666 functions, with everything that they call. Next would be calls to other modules, strings and floats. Its README says what it covers and what it trusts.

## Next, on the person's word: NB goes 64-bit

The person, 2026-12-28: "We are officially going 64. Much faster. First need to update dictionary, so after thats done yes to
update kernel. 350kb no longer the cap. Its what the 64 will take."

- Order: NEos's dictionary is updated first (their side). Then this kernel: the new i64 and f64 words in `words`, `steps`,
  `machine`, `parse` and `native`, with their proofs, following NEos's branch `claude/nb64` word for word.
- DONE 2026-12-28, after the dictionary was synced (NEos c4f3f424): the interpreter, the parser and the loop know the 62 words
  (ARCHITECTURE.md). Left: machine code for each word as in NEos's nb_native.c (now a call of the interpreter's function), the
  route without C, and a run on the Pi with modules that NEos has translated again.
- The kernel image may be larger than 350 KB.

## To do later: more of the kernel in Rattle

On 2026-12-25 the Pi image is 9,293 lines of Rattle, 3,750 lines of C that we wrote and 2,105 lines of NEos's C (lines of code, without
the meter): 61 of 100 in Rattle. The person asked for 90. After the USB timing, in this order:

1. The kernel's own bookkeeping: `run.c`, `loop.c`, `load.c`, `input.c`, `services.c`, `main.c` (about 1,650 lines).
2. Reading the modules and files from the card: `source.c`, `files.c`, `card.c` (about 780), and since 2026-12-29 writing them: `save.c`
   (about 400).
3. The kernel's side of USB and the screen: `usb.c`, `canvas.c`, `fb.c`, `boot.c` (about 770).
4. NEos's shape drawing (`draw_shapes.c`, 780) leaves when drawing is a module's, as NEos plans for the pointer.
5. NEos's SD card driver and boot reader (about 1,330), last. These stay in the kernel by the person's decision, so 90 needs them.

The start-up assembly, the memory mapping and the reads and writes of hardware registers stay C or assembly: about 400 to 500 lines.
Each part says whether it is proven or only written in Rattle. A driver's proof is as good as its description of the hardware.

## What can run at the same time

```
stage 2 ─ 1 save ─ 2 Bazel ─ 3 known proof ─┬─ 4 gate ───────┬─ 7 core ─┐
                                            ├─ 6 C to ARM64 ─┴──────────┴─ 8 boot ─ 9 own ARM64 ─ 10 prove it
                                            └─ 5 compiler bugs
```

## What could stop us

| Risk | What we would do |
|---|---|
| The machine is lost before stage 2 | Start the bootstrap again. The pushed work is safe. |
| Memory runs out in stage 1's MIR batches | The script limits its jobs by free memory, and there are 28 GB of swap |
| The gate needs more of the library than `core` | Prove that crate too, which costs time and not trust |
| A compiler bug touches our code | Reduce it, write around it, and note it here |
| The ARM64 proof is too large | Keep step 9 as tested code, and claim only what step 10 reached |
| Real MIR needs far more operations than counted | Keep the kernel to simple code, with no `std`, `dyn` or threads |
| `usb.nb` is too slow when interpreted | It makes about 14,000 register calls a second at rest, and a round of about 40 has to fit in a few steps of 125 µs. Measure it on the board early. If it is too slow, move the time-critical round into one general kernel call. |

## What we may say at the end

**"A kernel with a proven core."** The rules would be proved of the MIR. The front end that made the MIR, the step through C, the C
compiler, the boot code and the hardware stay trusted or tested.

After step 10: **"a kernel whose core is proven down to its ARM64 instructions."** The C compiler and our translator drop off that list.
The front end, the ARM model, the boot code, any trusted lock and the hardware stay on it. "A mathematically proven kernel" would claim
more than either.
