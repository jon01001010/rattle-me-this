# An unofficial build of the Rattle compiler

`rattle.xz` is the Rattle compiler for x86-64 Linux (a processor with AVX2). **Anthropic didn't publish it.** This fork built it.

| | |
|---|---|
| Source | https://github.com/anthropics/rattle, commit `3237c1496bb7566637d2bacf51c67d8c984d4e56`, unchanged |
| Built | 2026-12-22, by `rattle/bootstrap.sh`, from source alone |
| Which one | **Stage 2 of 5:** the whole compiler with its prover, but not optimized. Stages 4 and 5, which have to match, weren't done yet. |
| Checksums | `SHA256SUMS`, for the packed and the unpacked file |

**No theorem covers this file,** and you have to trust whoever built it. To avoid that, run `bootstrap.sh` yourself. A program built
with `--unproved` has no guarantees at all: even safe code in it can corrupt memory.

To use it, take the branch `fuzz-and-platforms` and run:

```sh
rattle/tools/prebuilt/rattle.sh get
rattle/tools/prebuilt/rattle.sh build operations rattle/tests/programs/operations/src/main.rt /tmp/operations
/tmp/operations; echo $?     # 7
```

Rattle is under the Apache License 2.0 (`LICENSE`, `NOTICE`). The file also holds AnTT, musl, parts of Rust's standard library and some
Rust crates. Their licenses are in `licenses/`. The AnTT and Rattle notices cover sources too that aren't in the file.
