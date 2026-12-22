# Comparing with rustc

`compare.py` looks for miscompilations in the front end. It builds [random programs](../../tests/random/README.md) with Rattle and with rustc, and compares what they print and how they end. It needs Linux, Python and rustc, and was tested with Python 3.13 and rustc 1.97.

**This is a draft. It has never run with the real compiler,** only with a stand-in that wraps rustc.

```sh
tools/rustc-compare/compare.py sample --rattle build/rattle --library bazel-bin/library
tools/rustc-compare/compare.py fuzz 1 20 --topics pair,numbers,order --findings /tmp/findings \
    --rattle build/rattle --library bazel-bin/library
```

Run `sample` first. It compares both compilers with the log in `tests/random/sample`, so it shows whether the command lines are right. `--library` is the folder that holds `core/core.rti` and so on, [built with their code](../../README.md#building-without-proofs). `--topics` takes names from `tests/random/src/topics`, `pair` for the programs of two crates, or `all`.

## What it does

1. It generates a program from a seed and a topic. Without `--generator`, it builds `random_program` with rustc, since its source is Rust but for a few attributes.
2. It blanks the lines that Rattle refuses, each with the rest of its block, until Rattle accepts the program.
3. It spells the program for rustc and blanks what that refuses, until both accept the same lines. A line that only one side accepts goes to `acceptance.jsonl` with the error. Most of those are documented limits, or need a line that went before, but one that only Rattle accepts may be a hole in its checks. `--one-way` skips the search for lines that only rustc accepts, which takes about as long as the rest.
4. It runs each case of both programs. A run that reaches a limit under rustc, or varies from run to run there, settles nothing. Neither does a panic in a program of two crates, since plain Rattle's operators owe a proof there.
5. It shrinks a mismatch by removing blocks and lines, while both accept the rest and still differ.
6. If no rule in [`differences.py`](differences.py) explains the result, it saves both spellings, both outputs, a report and `rerun.sh`, in a folder named after the topic, the seed and the case. A compiler that crashes, or fails without naming a line, is saved too.

It exits with 1 if it saved a mismatch. `compare.py check FOLDER` runs a saved case again.

## Reading a result

- **A documented difference isn't always caught.** The [dialect's gotchas](../../tests/dialect/README.md#gotchas-in-lookup) about which method a call picks have no rule, so check a mismatch against them and the [known bugs](../../docs/THREAT_MODEL_DETAILS.md#known-bugs-in-the-front-end).
- **A rule can hide a bug that looks alike.** The summary counts what each rule explained, and the harness looks for up to two more mismatches in such a case.
- **Unsafe code may have lost its reason to be sound** as the case shrank. The report warns of it. It also says if rustc's own optimized build disagrees.
- **A mismatch may be in the twin,** which `programs.py` spells. Only the sample's log checks that spelling independently, and only for programs of two crates. Named impls follow the comments in `named.rt`.

The topic `foreign` isn't supported, since it links foreign code. The files that the topic `files` starts with are a guess.

## Running untrusted programs

Generated programs are untrusted, and an unproved build of even safe code can corrupt memory. Each run gets a new temporary folder as its working directory and home, few environment variables, no input, and limits on its time, its memory and the size of its output and files. Its process group is killed when it ends. Both compilers get limits on time, memory and file size too.

**That contains accidents, and not attacks.** A program runs as you. It can still:

- read, change and delete any of your files, and use the network;
- fill the disk with many files, or start many processes;
- outlive its run, by starting a session of its own;
- go over the memory limit for a moment, since what a run holds is only sampled. `--run-address-space` is a hard limit, but for each process.

So run it in a container or a virtual machine without your files. `--runner` puts a command before each generated program, such as a sandbox's. It doesn't cover the compilers. The sandbox has to pass on the program's exit status and signals, let it read the harness's temporary folder, and let it write to the current directory.

## Testing

`test_compare.py` takes about ten minutes. `fake_rattle.py` stands in for the compiler there: it can refuse lines, accept wrong ones, crash and miscompile.
