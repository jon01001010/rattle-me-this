# A kernel with a proven core

The goal is a small kernel for the Raspberry Pi 3B+ whose decisions are written in Rattle and proven. It follows the design of
NEos, whose kernel is a trampoline: everything else is a module, and the kernel decides who may call what.

**Status: the first piece is proven: the call gate in `gate/` (2026-12-22, with no axioms of our own).** Everything else is still to do. `reference/` holds answers from NEos's C.

## What a proof would and would not cover

| Part | On the Pi |
|---|---|
| Who may call what, and domains | **Proven** |
| Budgets and nesting | To be proven, next |
| Module registry, the bridge that copies arguments, queues between cores | To be proven, later |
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
- That the registry calls `fence` for each new or replaced module, and that every call goes through `find`.
- That a module can't write outside its memory. That is the interpreter's part.
- Anything about budgets and nesting (rules C and K of `reference/gate_core.h`), which come next.

NEos's gate also has shares between domains, and an exception for a module's own functions. This one needs neither: nothing is shared, and
a module's calls to itself don't go through the gate.

```sh
bazel build //gate                  # the verdict: about 5 minutes the first time, and then seconds
bazel run //gate:gate.dev           # the quick check, while editing
python3 gate/break.py               # breaks the gate in 18 ways, and checks that each is refused
```

A refusal by `break.py` means that the proof no longer fits the code, which a harmless change can cause too.

[The plan](PLAN.md#step-2-set-up-bazel) says how to get Bazel, and `rattle/tools/prebuilt/rattle.sh get` fetches the compiler. Copy it to
`rattle/build/rattle` for Bazel.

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
