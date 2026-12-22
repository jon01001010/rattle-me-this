# A kernel with a proven core

The goal is a small kernel for the Raspberry Pi 3B+ whose decisions are written in Rattle and proven. It follows the design of
NEos, whose kernel is a trampoline: everything else is a module, and the kernel decides who may call what.

**Status: the call gate (`gate/`), the clamps (`clamp/`) and registration (`registry/`) are proven (2026-12-22, with no axioms of our own).** Everything else is still to do. `reference/` holds answers from NEos's C.

## What a proof would and would not cover

| Part | On the Pi |
|---|---|
| Who may call what, and domains | **Proven** |
| Clamps and nesting | **Proven** |
| Registering modules and functions | **Proven** |
| The bridge that copies arguments, queues between cores | To be proven, later |
| NB's checker and interpreter: a module touches only its own memory | To be proven, later. The gate alone doesn't separate modules. |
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
- That a module can't write outside its memory. That is the interpreter's part.

NEos's gate also has shares between domains, and an exception for a module's own functions. This one needs neither: nothing is shared, and
a module's calls to itself don't go through the gate.

```sh
bazel build //gate                  # the verdict: about 5 minutes the first time, and then seconds
bazel run //gate:gate.dev           # the quick check, while editing
python3 break.py gate               # breaks it in 18 ways, and checks that each is refused. Also `clamp` and `registry`, in 17 each.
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

## Order of work

1. The call gate and domains.
2. The registry, the bridge, a module's memory, NB's interpreter and the queues, still without hardware.
3. A thin layer for the Pi that boots and calls the proven core.

[The architecture](ARCHITECTURE.md) is what we follow, and [the plan](PLAN.md) has the steps, commands and checks.

## Reference

`reference/gate_core.h` is copied unchanged from NEos (`neos-os-`, commit 7bb88b4), which is under MIT or Apache-2.0.
`reference/answers.c` prints its answers for 1,008 cases of `gate_visible` and `gate_share`, and checks them against rules N, D and F
and part of S, restated separately. `answers.txt` is its output.

```sh
cc -O2 reference/answers.c -o /tmp/answers && /tmp/answers | cmp - reference/answers.txt
```
