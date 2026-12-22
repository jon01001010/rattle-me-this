# C test programs

Small C programs, each with a list of calls, for testing translation between C and other languages and output for ARM64.
They come from the fork owner's `pipeline-` repository (`tests/pipeline`, commit 505ef27), and are used here under Apache-2.0 with the owner's permission.

`compare.py` builds each program for this computer and for a Cortex-A53, as in a Raspberry Pi 3B+, runs the second under
`qemu-aarch64`, and compares every call's result bit for bit, except that any NaN equals any other.
It tests the C compiler and emulator, and no Rattle code: it is the baseline for a backend that emits C.

```sh
tools/c-programs/compare.py            # or name programs, as in: compare.py p1_add p36_vm
```

It needs `gcc`, `aarch64-linux-gnu-gcc` and `qemu-user`. Calls marked `t` rely on undefined behavior in C and are skipped.
