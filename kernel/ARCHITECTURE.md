# The architecture that we follow

This is NEos's design, read from its `CLAUDE.md`, its `rings`, `checked` and `prove` notes, and its code (commit 9a831bbd, 2026-12-23). NEos itself is
read-only for us. It gets about 40 commits a day, so fetch it before looking anything up. Read its notes whole: they are a diary, and the
newest entry on a subject counts. What is still open for the new kernel is at the end.

## How far we have followed NEos

We follow the working kernel of `neos-os-`, branch `claude/lucid-gauss-w2uvo5`: copy only, never changed from here. NEos goes on
meanwhile, and what it puts right in its kernel does not come here by itself, since ours is written anew. Two things were missed that
way: the look (NEos 2026-12-26, seen by the person on 2026-12-29) and lines of more than 64 words. So this list is kept: **what NEos
changed in `nb/`, `kernel/`, `host/`, `shell/`, `fs/` and `init/`, and what became of it here.** It is brought up to date at the daily check and before each card.

    git log --oneline LAST..origin/claude/lucid-gauss-w2uvo5 -- nb kernel host shell fs init

Modules on our cards: those of NEos's card of 2027-01-02 (2377606c), 320. Changes in the kernel looked at up to: 9137946e (2027-01-02).

| NEos | What | Here |
|---|---|---|
| 3da5c3f9, 12-28 | A folder's list is walked once | Yes, card 16 |
| 34bc31c4, 12-29 | Three wrong answers of the 64-bit words, in machine code only | Not needed: our machine code calls the interpreter's function, which was right. To be taken when these words get code of their own |
| 34bc31c4, 12-29 | The checker's table of a call's kinds | Yes, card 20, with `checker.nb` |
| 2e8d62b8, 12-29 | A line may have any number of words | Yes, card 19. Here at most 16,384, and more are refused |
| b779b048, 12-29 | The screen goes dark; `host_pointer(7)` asks for the pointer's shape again | Yes, card 20 |
| 53b40f38, 12-29 | Letters beyond English | Comes with `draw.nb`. **No** in the C that draws when there is no `draw.nb` |
| ec578964, d04fe6e6, 2494e56f, a08c2c3a | Moving, copying, folders, a second card | In `fs/`, which here is the module `storage.nb`: on card 20 with the modules. Not tried |
| 3534cdaa, 12-29 | Texts of more than 32,000 bytes | In the modules. In the kernel only a line for tracing |
| 1f932031, 01-01 | A module may hold 192 MB (64 MB before), for the browser's pictures | Yes, card 20 (`memory::MOST`, 3072 pages). All modules together have 256 MB here (`FRAMES`); NEos's heap is 512 MB, with more in it than modules' memory |
| 1f932031, 01-01 | `host_mem_of(name, what)`: how much memory a module holds | Yes, card 20. Here a `mem_grow` refused in an interpreted function isn't counted |
| 155258e1, 01-01 | Several files read from the card at once | In `fs/`: on card 20 with `storage.nb`. Not tried |
| d9059d15, 2d3ae1a2, 58eb0053, 01-02 | The card read many sectors a command, at 25 MHz, and ahead, each only where it proves itself at the start | Yes, card 20: NEos's `pi_sdhost.c`, unchanged. Not seen on a Pi here |
| d9059d15, 01-02 | A `malloc` without room no longer stops the system | Not needed: there is no `malloc` here |

What NEos's kernel had before that and ours has not is under "Open for the new kernel" and in `pi/screen/README.md` (the stubs).

## In one page

- **There are two kinds of code: the kernel, and modules.** The kernel is a trampoline. Everything else is a module.
- **A module is an `.nb` file,** which is WebAssembly as readable text, with a header (`cas9`) and a footer of settings (`cas10`). It is
  checked and built on the device. Nothing is shipped compiled, and the text is never lost.
- **A call names only the function.** The kernel finds the module that has it.
- **Every call between modules goes through one place,** on the caller's core.
- **Modules share no memory.** Text and buffers are copied from the caller to the callee, and results are copied back.
- **It is event driven and quiet.** Nothing runs unless the person did something or left something open. There is no preemptive
  scheduler and no timer sweep.
- **Only the person trusts a module.** A new one is fenced, and none of its code runs until their own key or tap allows it.

## A call, step by step

| # | Step | In NEos |
|---|---|---|
| 1 | The module's code calls a function by name | `extern_tramp` |
| 2 | Find who provides it: the caller's own domain first, then what it may see | `kernel_provider` |
| 3 | Copy in what text and buffer arguments point at | `bridge_collect`, `bridge_put` |
| 4 | Enter the gate, by `svc #1` | `kernel_call_prep`, `gate_entry` |
| 5 | Take the lock. Check that it exists, may be seen, has the right arguments, and is within its limits. | `kernel_gate_body` |
| 6 | If the module is placed on another core, queue the call there and wait | `run_remote` |
| 7 | Check the depth, let go of the lock, and run the module | `run_here` |
| 8 | Take the lock again, copy `out` buffers back, and return | `bridge_finish` |

Step 3's copies are made on the callee's core, just before and after it runs.

## Domains

| Domain | Who | May reach |
|---|---|---|
| 0, nobody | Any module that hasn't been placed, so a bug fails safe | Its own functions |
| The system, a new random number at each boot | The kernel's services and the modules in `MODULES` | The system's functions |
| Others, a new number each | Modules from elsewhere (`FOREIGN`) | Their own domain's functions, and what is shared with it. **NEos decided to share nothing.** |

**The system never calls a fenced module either** (rule F, 2026-12-18). And trusting one works only while the person's own key or tap is being
handled: the shell sets a mark for that moment, and clears it after. A module or the agent that asks at any other time only makes a pop-up
appear, which the person answers.

A fenced module's pictures and text can be shown, since that only reads its file. Trusting it moves it to the system's domain.

## What keeps modules apart today

| Wall | What it rests on |
|---|---|
| A module's code touches only its own memory | **NB's bounds checks,** in the interpreter and in the native compiler |
| Code can't be written, and data can't be run | The MMU |
| Compiled code at EL0 with a map of its own | The MMU. It is built, but only for modules outside the system. The system's modules run at EL1 by choice. |

So for the modules that run, the first wall is the one that counts. **A proven gate alone doesn't separate modules.** If one could write
outside its memory, it could change the kernel's tables and pass any gate.

## Rules that already exist

NEos states these, and CBMC checks them for small sizes with `make prove`. They are what we should prove for all sizes.

| Place | Rules | File |
|---|---|---|
| The gate | N D F S P R C K, in [the README](README.md#the-first-rules) | `kernel/gate_core.h` |
| The bridge | W: the callee is written only in its bridge region. L: it is told no more than was placed. Z: a string has its 0. O: two arguments never overlap. B: an argument never arrives as the caller's address. F: the copy back stays in the caller's buffer. | `shell/bridge_core.h` |
| A module's memory | M2: an access that is given a place is within the module's most. M3: one that is refused is past it, or short of room. M4: each byte holds what was last written. M5: its two pieces stay in order. (Here there are no pieces, but frames: [why](README.md#a-modules-memory).) | `nb/nb_mem_core.h` |

NEos's own roadmap (`checked`) sorts proof into **A, no faults**, **B, isolation** ("no module reaches another's memory or a call
its domain forbids") and **C, full correctness**, and doesn't plan C. **B is our goal too.** Rattle's safe code gives most of A as well.

## Hardware

Drivers are modules: `usb.nb`, `sound.nb`, `cyw43.nb` and others. The SD card's driver and the boot reader stay in the kernel. A module reaches
hardware only through calls that check its footer (`shell/shell_host.c`, "Drivers as modules"):

| Footer | Allows |
|---|---|
| `mmio: START END ...` | Reading and writing whole, aligned 32-bit registers in these ranges, and only from 3F000000 up to 40100000 |
| `fw_tags: TAG ...` | Sending these requests to the firmware, with at most 32 numbers each |
| `dma: BYTES` | A transfer area of its own in the kernel, 1 MB at most. The module copies in and out of it. |
| `dma_regs: FIRST STEP COUNT` | These registers take a place in that area. The kernel writes the real address. |

A controller that moves data by itself can write anywhere in memory, and the Pi 3 has nothing in hardware to stop it. So this check is part
of the isolation claim. Reading it for a proof turned up two things that it leaves to the driver:

- **Which registers hold addresses.** The footer says so. A register that is in `mmio` but missing from `dma_regs` takes any address. For
  the proof, the kernel needs its own list.
- **How long a transfer is.** Only its start is checked. One that starts near the end of the area can run past it. For the proof, the
  length has to be checked too, or the area needs enough spare room after it for the longest transfer.

NEos trusts a module once the person has accepted it, so there these aren't holes in its rules. A mistake in a driver could still reach other
memory.

## Working rules that we keep

- **Modules before the kernel.** The kernel gets general mechanisms, and never a feature.
- **First make it work as a module, and then right. Speed comes last.**
- **Every part has a limit,** even if it is switched off.
- What boots the machine stays in the kernel. NEos stopped moving things out, for reliability, at about 330 KB of at most 350 KB.
- Attacks come through software. Physical access and planted devices are out of scope.

## What Rattle changes

NEos lists 5 places where security is decided: the gate, memory maps, hardware grants, the loader, and events. Rattle fits them unevenly:

| Part | Fit |
|---|---|
| Gate, bridge, finding a name, registry, queues | Good. Plain data and decisions. |
| **NB's interpreter** | **Good, and the most valuable.** Written in Rattle, "a module touches only its own memory" can be proved with no model of the MMU. |
| Native compiler | Hard. What it writes is ARM code, so the proof would need the ARM model and more. |
| Memory maps, grants, events | Thin and trusted. Rattle has no model of the hardware. |

## Decided for the new kernel

**Modules are interpreted only, at first.** Speed comes later. The native compiler isn't part of the proven kernel. Compiled code could
come back afterwards, at EL0.

**Since 2026-12-25 "later" is here.** The crate `native` is NEos's `nb/nb_native.c` written again in Rattle, and `pi/screen/native.c`
runs what it makes (built with `-DNATIVE`). A module is compiled when one of its functions is first begun. The machine code only
computes: a call of a name still goes through `whole::turn`, so the gate, the clamps and the bridge are the proven ones, and a
function's end and a trap are closed by `whole` too. The code is not proven, and it runs at EL1, not behind a wall. What is checked:
Rattle proves that the compiler stays inside its tables; the screen tests pass with it, and `gfx` draws the same picture as the
interpreter. It ran on a Pi 3B+ the same day. **NB's words of 64 bits (NEos's nb64, 2026-12-28).** A number of 64 bits is two cells of the stack, low half below, so the
stack, the locals, the calls and the bridge are as they were. The 62 new words (81 to 112 whole numbers, 120 to 149 `f64`) are
`words::pair`, written from the cases of NEos's nb/nb_interp.c; `steps` knows them as `Op::Pair`, `machine` runs them, `parse` knows
their names. PROVEN of them: a word stays inside the stack and keeps its length, and the proofs of the loop hold with them. NOT
PROVEN: what a word answers. That is compared: with NEos's own cases, 35.8 million times as C here and as ARM64 (words/pairs/run.sh),
and through the whole kernel with NEos's own test module (pi/screen/test.sh nb64). Machine code calls the same function for these
words, as it does for `f32`: right, and slower than NEos's own machine code for them, which is still to come here. The route
without C (arm64) does not know `f64` yet.

**The card, to look at (2026-12-28).** While the desktop runs, modules may read the SD card as in NEos: `host_card_list`,
`host_card_read`, `host_block_read` (what storage.nb reads with; the kernel tells it to mount the card before the modules start),
`host_card_volume`, `host_card_stat` and `host_load_failed` (pi/screen/card.c, services.c). It is C, and not proven. A folder is walked
once and kept while its entries are asked for in turn, where NEos walks it again for each. Ejecting
and mounting by a module are still stubs that say no.

**Writing the card (2026-12-29).** As NEos's exo kernel does it (its fs/fat_call.c and the saving in shell_host.c): FAT is the work of the
module storage.nb, with its journal, which the kernel calls by name, 4 KB a call; the kernel writes only the sectors that storage.nb hands
it (`host_block_write`). It is C (pi/screen/save.c), and **nothing of it is proven**.
- What is saved, 1.5 seconds after the last key: a module's footer values, its data blocks, and a module that was made while the system
  runs (the IDE's SAVE). When only footer values changed, only the footer is written. `changed:` lists what changed, so that an update of
  NEos keeps it.
- A new file is the old one with the changed parts put in; the rest is carried over byte for byte. NEos builds the file anew from what it
  keeps, in its own order of keys. A default that a module was only given is not written, and NEos writes it. The loop saves one module at
  a time and looks after the pointer between two.
- A save that fails is kept in memory with the reason: `host_unsaved`, `host_save_again`.
- Modules write files with `host_card_append` and `host_card_delete`, under NEos's rules: folders of the top only, never UPDATE, never the
  file of a loaded module. `host_card_rescan` loads new files of MODULES. `host_mod_delete` works as in NEos.
- **Not there:** a new module from elsewhere (FOREIGN: sdinspect's "make it a module?") is written to the card and not loaded, because it
  needs a fence until the person accepts it. The person is told so by a pop-up. The folder UPDATE is not merged at the start. The
  listeners `footer_changed` and `block_changed` are not told, so rollback.nb's journal has only what modules were made or replaced.
  `host_power` is still a stub: nothing is lost by it but what changed in the last 1.5 seconds.
- Measured in QEMU: test.sh save (all of it there at a second start, FAT sound by fsck.vfat), and cut.py: the power gone after each of the
  writes 0 to 72 of a save of 33 KB. The file was as before 65 times and as after 8 times, and never anything else. A write that is cut
  off in the middle of its up to 8 sectors was not tried.

**Drawing (2026-12-29).** As in NEos's exo kernel, a module draws, not the kernel: calls are queued, `draw.nb` is called once for each
picture, and the kernel fills in the records that it hands back (pi/screen/canvas.c). `draw.nb` reads the look's colours from `style.nb`
and draws smooth letters. Until then this kernel drew with NEos's C and the modules' own colours, so the look of 2026-12-26 was missing:
seen by the person, not by a test. test.sh desktop now draws one desktop three ways: `draw.nb` without its look is the same as NEos's C,
pixel for pixel, and with it orange and grey. An image without `draw.nb` still draws with the C; NEos's exo kernel draws nothing then.
Measured in QEMU, the same window moved and words typed: 63 ms a picture against 29 ms with the C, as machine code; 630 ms interpreted.
NEos does this work on another core.

**What a kernel service answers (2026-12-29).** The first module that named a service decided for all whether it answers. If that one
asked for no answer, a later one that wanted it was refused: `host_cas10_put` from settings, calc, sheet and four more. Now each service
answers, and whoever wants none leaves it. Still refused at the call: `net_read` from paste, receive and far, and `field_put` from gguf
and recovery, which ask for them in another form than the module that offers them has.

**Two functions of one name (2026-12-29).** A call says only a name, so which of the two would run? NEos's checker calls it an error since
2026-12-28. Here `parse::build` refuses such a text, and `parse::twice`, which finds them, is proven: it names the first function whose
name an earlier one has, and if it names none, all names differ. That `build` asks it is plain to read and not part of a contract. The
person sees a pop-up (NEos's notices.nb) with the module and the function to rename. NEos loads the module and refuses its first call; here
it is not loaded. None of the 299 modules of NEos's card has two.

**A module's `// budget: N` and its room to grow (2026-12-28).** NEos gives each module its own count of steps for a call, N if its
header names one (a picture's decoder needs 2,000,000,000). Here the steps of one call from outside are one sum, so a call of a
module that names N adds N to what is left: no module gets less than in NEos, and the sum of a call can be more. NEos lets any module
grow to 3,072 pages (192 MB, since 2027-01-01), and so does this kernel: whoever loads a module says how far it may grow
(`load::add`'s `most`), and the proven loader holds that to `memory::MOST`. Every module's map is laid out at load, and 3,072 pages
of map are 0.75 MB, so the glue gives that room only to a module whose text has the word `mem_grow` (72 of the card's 320), and the
others none, since they never ask.

NEos's `// place:` lines (2026-12-24 there) are read by its own nb_place.h, copied as pi/screen/place.h: the data is in
the module's memory before its first call, and a module whose data can't be placed does not run. After a trap the kernel calls the
module's `NAME__nb_after_trap`, once nothing runs (written, never seen to run in a test). A name that the kernel's own function answers is bound as in NEos: the proven loop routes the
first such call of a module, and later ones go straight to the function, uncounted by the caller's clamp, until a module comes or goes.
A name that a module answers is routed by the proven loop every time. (Interpreted modules: every call, as before.) Where it leaves NEos's way is said at the top of `native/src/lib.rt`.

**NB doesn't change.** It has 71 words, all on 32-bit values. The new kernel takes exactly those, so today's `.nb` files run as they are.
The pipeline's `NB-DICTIONARY.md` lists them, and matched NEos's code at 7bb88b4 word for word and number for number. What needs
more, such as 64-bit maths, is a module. So the interpreter can be proved once, against a language that stays still.

**The interpreter is in the kernel, and the checker isn't.** As NEos decided on 2026-12-16: "What the kernel needs to boot should stay in".
That is the parser, the bytecode maker and the interpreter. (The person, 2026-12-23: "that was immovable".) The checker is the module
`checker.nb`. So the interpreter has to be safe for any bytecode at all, and not only for what a checker has passed.

**Every new module is fenced, and only the person can accept it.** Until then it can't do anything. A module is on a domain or it isn't, and
a name is looked up in the caller's own domain and nowhere else. So a fenced module isn't refused: there is nothing for it to call, and
nothing can find it. (The person, 2026-12-22: "All new modules need user to accept them, all are fenced and cant do anything. The os is
domain dependent, anything not on the domain has no where and nothing to call".)

**The architecture stays NEos's.** (The person, 2026-12-22: "Keep same architecture. Yes a module can change others...but only user can
accept a module so its attack surface is usb in a parking lot".) So:

- The person's accept is the one way in. What is inside is trusted, and system modules may change each other.
- The IDE stays trusted, as decided on 2026-11-29: what it makes joins the system at once.
- The main way to attack it is to get the person to accept something bad, like a USB stick found in a parking lot.

**Security in proportion.** (The person, 2026-12-23: "be security aware. But when the only ways in are browser and maybe open ports.
Lay off the gass a bit".) The ways in are the browser and perhaps an open port. So:

- Proofs go where data from outside arrives, and to the walls between modules. A new wall inside the system needs the person's yes first.
- The footer stays as in NEos: any system module may change any key, also the ones that the kernel acts on (`mmio`, `fw_tags`, `dma`,
  `dma_regs`, `native`, `level`). Asked on 2026-12-23, and not locked.
- `hardware/` went further than NEos in three places before this was said (the kernel's list of address registers, the check of a
  transfer's length, the reset of a pair). They are kept unless the person says otherwise, and no more are added.

**So nothing is shared between domains.** NEos has a list of shares and decided not to use it. The new gate doesn't have one.

**NEos's way is the default, also for how a thing is done.** (The person, 2026-12-22: "maybe defer to the already working kernel for how
to??") We leave it only where the proof needs that, and say so first. So far:

| What | NEos | Here | |
|---|---|---|---|
| A module's memory | Two blocks that grow, move and join | Frames from one pool, each with its owner | Kept: "Keep mem pool and adjust if there is an issue". |
| The bridge finds no room | Decided for each argument | Decided for all of a call's arguments together | They point nowhere, as in NEos. |
| Functions that are open in a module | The interpreter calls itself for each, on the kernel's stack | A list of 256, beside the module's stack | The same limits and errors. The kernel's stack can't run out, however deep a module calls. |
| A call to another module, from the interpreter | The interpreter calls the kernel's function | The interpreter stops and says which function it asks for. The kernel does the call and goes on with the module. | So that the proof shows that a module has no other way out. |
| Reading memory that isn't held | Takes memory for it | Gives 0, and takes none | NB can't tell, but a module that only reads can't run out of memory. |
| Tables of modules and functions | Grow, and are searched by a hash | Fixed size. A call goes over a chain of the functions with its name, which is built again after a change | Names are numbers here, so no hash is needed. |

## Where NEos has already written it down

Read these before designing a part.

| For | Read |
|---|---|
| The roadmap to a proven kernel, in 7 steps | `modules/shell/checked.nb` |
| What is already checked for small sizes, and what comes next | `modules/shell/prove.nb`, `tests/cbmc/` |
| What NB code may do, and its limits | `NB-DICTIONARY.md` in `pipeline-`, "Encoding and limits" |
| How modules are loaded, and late loading | `CLAUDE.md`, "Lazy load" and "Kernel tables" |
| What each kernel function has to do | The tests: `tests/test_ktables.c`, `tests/test_domains.c`, `tests/security/` |

## What else `kernel.c` does

Read in full on 2026-12-22. Beside the call path, the new kernel needs these:

- **A name that several modules provide is refused** (`resolve_owner` in the shell). The gate does this.
- **An entry isn't reused while anything still points at it.** A module can't leave while it is busy on another core or has calls waiting,
  and a new one in its place starts with nothing.
- **The kernel's own C counts as the system,** also in the middle of a module's call (`kernel_own_begin`).
- **States:** only a module that is ready is called. Loading, dead and crashed ones aren't, and the number of arguments has to match.
- **Clamps, set by the guard module:** open, limited, own (changes no other module's file), and hard (only what is on its list). A clamped
  module can't change any clamp.
- **Depth:** 32 nested calls on a core, and 128 KB of its stack is always left.
- **Cores:** heavy modules get one of their own. A module moves only while it is idle. This decides speed, not safety.

Added since, read on 2026-12-23:

- **Four cores are the default.** The SD zip carries one kernel, `kernel8-exo-4core.img`.
- **A module can arrive already built,** as bytes that start with `NBW1` (`nb_bytecode_read`). The loader is a module that makes them. The
  kernel's own parser builds the loader, and what that needs. The reader believes no count or length.
- **A count of calls for each pair of modules** (`host_edge`), for at most 64 callees each, and **the last 64 KB of the log**
  (`host_log_text`).
- **Modules that listen for changes:** `footer_changed`, `block_changed` and `module_changed`.
- **Names:** at most 127 letters for a function and 32 for a module. Our registry has only numbers so far.

## Open for the new kernel

1. **When permission counts for a queued call.** NEos checks when it is queued. This hardly matters there, since nothing is shared with a
   fenced module and none of its code runs. It matters if we ever take trust or a share back.

## Still in the kernel, and meant to leave it

- **Drawing the pointer.** Its shape is the pointer module's (`pointer_shape`); putting it over the screen is `cursor_show` in
  `pi/screen/loop.c`, a copy of `pointer_show` in NEos's `init/kernel_main.c`. NEos's `CLAUDE.md` says to move it to the pointer module
  (kernelout step 3). When that module draws it, ours goes too. (The person, 2026-12-25: "the pointer still in the kernel?")
