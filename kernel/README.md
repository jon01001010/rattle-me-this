# A kernel with a proven core

The goal is a small kernel for the Raspberry Pi 3B+ whose decisions are written in Rattle and proven. It follows the design of
NEos, whose kernel is a trampoline: everything else is a module, and the kernel decides who may call what.

**Status: nothing is proven yet.** This folder holds the rules, and answers from NEos's C to compare the Rattle version with.

## What a proof would and would not cover

| Part | On the Pi |
|---|---|
| Who may call what, domains, budgets, nesting | To be proven |
| Module registry, the bridge that copies arguments, queues between cores | To be proven, later |
| NB's checker and interpreter: a module touches only its own memory | To be proven, later. The gate alone doesn't separate modules. |
| Translation from Rattle's MIR through C to ARM64 | Tested, not proven |
| A generator of our own from MIR to ARM64, later | To be proven, if [step 10](PLAN.md#step-10-prove-the-arm64-code) works out |
| Boot, MMU, exceptions, timer, UART | Trusted, and kept small |

Rattle's own theorem about executables covers x86-64 Linux only, and Rattle has no model of ARM64 or of the Pi's hardware.
See also [Rattle's threat model](../rattle/docs/THREAT_MODEL.md).

## The first rules

These are the call gate's, from `reference/gate_core.h`. Each is to become a contract.

| Rule | In words |
|---|---|
| N | A module in domain 0 reaches only its own functions. |
| D | A module in another domain reaches its own functions, its domain's, and the system functions shared with it. |
| F | The system reaches only the system's functions, so it never runs a fenced module's code. |
| S | Only the system shares, only a system function is shared, never with domain 0, and the list stays in its room. |
| P | The system finds a fenced module's function by name only if the name starts with the module's. |
| R | A new domain's number is not reserved or in use. |
| C | Calls in each second of the clock stay within the budget. |
| K | Calls nest at most to a fixed depth, and the depth comes back. |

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
