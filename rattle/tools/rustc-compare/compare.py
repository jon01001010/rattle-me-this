#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Looks for programs that Rattle's front end and rustc compile to different behavior. See README.md."""

import argparse
import collections
import json
import os
import re
import shlex
import shutil
import sys
import tempfile
from dataclasses import dataclass

import compilers
import differences
import programs
import sandbox

TREE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RANDOM = os.path.join(TREE, "tests", "random")
MIB = 1 << 20

# These need crates of rustc's to be linked into Rattle's program, by way of an --image.
UNSUPPORTED_TOPICS = {"foreign"}

# How often to look for a second mismatch beside a documented one.
OTHER_CORES = 3


class Stuck(Exception):
    """A compiler failed, and named no line that could go."""

    def __init__(self, compiler, program, report):
        super().__init__(f"{compiler.name} failed on no line of the program")
        self.compiler, self.program, self.report = compiler, program, report


@dataclass
class Difference:
    rattle: sandbox.Outcome
    rustc: sandbox.Outcome
    # Two runs of Rattle's program differed.
    is_unstable: bool = False


class Harness:
    def __init__(self, options, scratch):
        self.options = options
        self.scratch = scratch
        self.counts = collections.Counter()

        compiling = sandbox.Limits(options.compile_seconds, options.compile_memory * MIB, file_bytes=1 << 30)
        self.running = sandbox.Limits(
            options.run_seconds, options.run_memory * MIB, options.run_address_space * MIB, options.run_output * MIB
        )
        self.rattle = compilers.Rattle(
            shlex.split(options.rattle), os.path.abspath(options.library), RANDOM, compiling,
            options.dependencies.split(","), shlex.split(options.rattle_flags),
        )
        folder = os.path.join(scratch, "support")
        command = shlex.split(options.rustc)
        self.rustc = compilers.Rustc(command, RANDOM, compiling, folder, shlex.split(options.rustc_flags))
        self.optimizing = compilers.Rustc(command, RANDOM, compiling, folder + "-O", ["-Copt-level=2"])

    # Step 1.

    def generate(self, generator, seed, topic):
        words = [*generator, str(seed)] + ([topic] if topic else [])
        limits = sandbox.Limits(60, 1024 * MIB)
        with self.folder() as folder:
            outcome = sandbox.run(words, folder, limits, folder)
        if outcome.status != 0 or outcome.limit:
            raise SystemExit(f"error: `{shlex.join(words)}` failed: {outcome.errors.decode(errors='replace')}")
        return programs.parse(outcome.output.decode(), seed, topic)

    # Step 2.

    def prune(self, compiler, program, on_refusal=None):
        """Blanks what the compiler refuses, until it accepts the rest."""
        turn = 0
        while True:
            build = self.build(compiler, program)
            if build.is_accepted:
                return program
            found = programs.blocks(program)
            blocks = [programs.block_of(found, index) for index in build.refused if program.lines[index].strip()]
            gone = {i for block in blocks if block for i in range(block[0], block[1] + 1)}
            if build.is_broken or not gone:
                raise Stuck(compiler, program, build.report)
            if on_refusal:
                for index, message in sorted(build.refused.items()):
                    on_refusal(turn, index, message)
            program = program.without(gone)
            turn += 1

    # Step 3.

    def agree(self, program):
        """Prunes a program until both accept it, and notes the lines that only one of them refuses."""
        if not self.options.one_way:
            # Rattle's refusals on what rustc accepts. The main loop finds the reverse.
            try:
                accepted = self.prune(self.rustc, program)
                self.prune(self.rattle, accepted, self.refusals(accepted, "rustc"))
            except Stuck as stuck:
                self.save_stuck(stuck)

        program = self.prune(self.rattle, program)
        while True:
            accepted = self.prune(self.rustc, program, self.refusals(program, "rattle"))
            if accepted == program:
                return program
            program = self.prune(self.rattle, accepted)
            if program == accepted:
                return program

    def refusals(self, program, accepting):
        def note(turn, index, message):
            # Later refusals may only follow from a line that went before.
            if turn > 0:
                return
            self.counts[f"lines that only {accepting} accepts"] += 1
            place = {"seed": program.seed, "topic": program.topic, "case": program.homes[index].case}
            entry = {"accepted_by": accepting, **place, "message": message, "text": program.lines[index]}
            with open(os.path.join(self.options.findings, "acceptance.jsonl"), "a") as file:
                file.write(json.dumps(entry) + "\n")

        return note

    # Step 4.

    def execute(self, executable, program, case):
        """Runs one case in a new folder, or in the person's sandbox if there is a --runner."""
        with self.folder() as folder, self.folder() as scratch:
            if program.topic == "files":
                _fill(folder)
            words = [*shlex.split(self.options.runner), executable] + ([] if case is None else [str(case)])
            environment = {"PATH": "/usr/bin:/bin", "HOME": folder, "TMPDIR": folder, "LC_ALL": "C.UTF-8"}
            return sandbox.run(words, folder, self.running, scratch, environment)

    def compare(self, program, case, executables):
        """Runs the two programs. Gives a `Difference`, or else a few words on why there is none."""
        rustc = self.execute(executables["rustc"], program, case)
        rattle = self.execute(executables["rattle"], program, case)
        expected, found = differences.record(rustc, "rustc"), differences.record(rattle, "rattle")
        if expected == found and expected[0] not in differences.RESOURCE_ENDINGS:
            return "cases that agree"

        if expected[0] in differences.RESOURCE_ENDINGS:
            return f"cases that end by {expected[0]} under rustc"
        if program.topic is None and expected[0] == "a panic":
            # Plain Rattle's operators owe a proof that they don't overflow, so its unproved program may do
            # anything here. No generated program of two crates panics otherwise.
            return "programs that overflow in plain Rattle"

        # A log that depends on the schedule or an address settles nothing.
        again = differences.record(self.execute(executables["rustc"], program, case), "rustc")
        if again != expected:
            return "cases that vary under rustc"
        again = differences.record(self.execute(executables["rattle"], program, case), "rattle")
        return Difference(rattle, rustc, again != found)

    def recheck(self, program, case):
        """Builds a program as it is and compares its runs. Gives nothing unless both accept it."""
        with self.folder() as folder:
            executables = {}
            for compiler in (self.rustc, self.rattle):
                build = compiler.build(program, os.path.join(folder, compiler.name))
                if not build.is_accepted:
                    return None
                executables[compiler.name] = build.executable
            result = self.compare(program, case, executables)
            return result if isinstance(result, Difference) else None

    # Step 5.

    def shrink(self, program, case):
        """Removes blocks and lines while the two still differ."""
        budget = [self.options.shrink_builds]

        def try_without(indices):
            nonlocal program
            smaller = program.without(indices)
            if smaller == program or budget[0] <= 0:
                return False
            budget[0] -= 1
            if not self.recheck(smaller, case):
                return False
            program = smaller
            return True

        is_smaller = True
        while is_smaller and budget[0] > 0:
            is_smaller = False
            for first, last in programs.blocks(program):
                if first < last and program.lines[first].strip():
                    # A block can go whole, or leave what it holds.
                    is_smaller |= try_without(range(first, last + 1)) or try_without((first, last))

            singles = [first for first, last in programs.blocks(program) if first == last]
            size = max(len(singles) // 2, 1)
            while size:
                for start in range(0, len(singles), size):
                    is_smaller |= try_without(singles[start : start + size])
                singles = [index for index in singles if program.lines[index].strip()]
                size //= 2
        if budget[0] <= 0:
            self.counts["shrinks that ran out of builds"] += 1
        return program

    def investigate(self, program, case):
        """Shrinks a mismatch and saves it, unless it is documented."""
        alone = program.only(case)
        if not self.recheck(alone, case):
            alone = program
            if not self.recheck(alone, case):
                self.counts["mismatches that didn't recur"] += 1
                return

        for _ in range(OTHER_CORES):
            core = self.shrink(alone, case)
            difference = self.recheck(core, case)
            if not difference:
                self.counts["mismatches that didn't recur"] += 1
                return
            rule = differences.documented(core.text(), difference.rattle, difference.rustc)
            if not rule:
                self.counts["MISMATCHES"] += 1
                self.save(core, case, difference)
                return

            # Something else may differ too, if the mismatch outlives a line of this one.
            self.counts[f"documented: {rule.name}"] += 1
            smaller = (alone.without([index]) for index in core.live())
            alone = next((it for it in smaller if self.recheck(it, case)), None)
            if alone is None:
                return

    # Step 6.

    def save(self, program, case, difference):
        name = program.name + ("" if case is None else f"-{case}")
        folder = self.new_finding(name)
        for compiler in (self.rattle, self.rustc):
            compilers._write(os.path.join(folder, compiler.name), compiler.sources(program))
        for name, outcome in (("rattle", difference.rattle), ("rustc", difference.rustc)):
            with open(os.path.join(folder, f"{name}.output"), "wb") as file:
                file.write(outcome.output)
            with open(os.path.join(folder, f"{name}.errors"), "wb") as file:
                file.write(outcome.errors)

        report = [
            f"seed {program.seed}, topic {program.topic or 'none'}, case {case or 'none'}",
            f"rattle ended with {differences.ending(difference.rattle, 'rattle')}",
            f"rustc ended with {differences.ending(difference.rustc, 'rustc')}",
            *self.warnings(program, case, difference),
            "",
            program.text(),
        ]
        self.finish(folder, program, case, "\n".join(report))

    def warnings(self, program, case, difference):
        if difference.is_unstable:
            yield "Rattle's program gives different results from run to run."
        if re.search(r"\bunsafe\b", program.text()):
            yield "It has unsafe code. Shrinking can remove what made that sound, so check it for undefined behavior."
        with self.folder() as folder:
            build = self.optimizing.build(program, folder)
            outcome = self.execute(build.executable, program, case) if build.is_accepted else None
        if not outcome or differences.record(outcome, "rustc") != differences.record(difference.rustc, "rustc"):
            yield "rustc's own -O2 build doesn't agree with its unoptimized one."

    def save_stuck(self, stuck):
        self.counts[f"programs on which {stuck.compiler.name} got stuck"] += 1
        folder = self.new_finding(f"{stuck.program.name}-{stuck.compiler.name}-stuck")
        compilers._write(os.path.join(folder, stuck.compiler.name), stuck.compiler.sources(stuck.program))
        self.finish(folder, stuck.program, None, f"{stuck}\n\n{stuck.report}")

    def new_finding(self, name):
        folder = os.path.join(self.options.findings, name)
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        return folder

    def finish(self, folder, program, case, report):
        saved = {
            "seed": program.seed, "topic": program.topic, "case": case, "lines": program.lines,
            "homes": [[home.crate, home.case] for home in program.homes],
        }
        words = [sys.executable, os.path.abspath(__file__), "check", os.path.abspath(folder), *self.options.shared]
        script = f"#!/bin/sh\n# Builds and runs this case again. It runs untrusted programs.\n{shlex.join(words)}\n"
        compilers._write(folder, {"program.json": json.dumps(saved, indent=1), "report.txt": report, "rerun.sh": script})
        os.chmod(os.path.join(folder, "rerun.sh"), 0o755)
        print(f"saved {folder}", flush=True)

    # The whole.

    def test(self, program):
        """Compares one program, and gives how many of its lines and cases were left."""
        try:
            program = self.agree(program)
        except Stuck as stuck:
            self.save_stuck(stuck)
            return 0, 0
        cases = program.cases()
        if program.topic is None and "fn main() -> u8 {" not in "".join(program.lines):
            cases = []

        mismatched = []
        with self.folder() as folder:
            executables = {}
            for compiler in (self.rustc, self.rattle):
                build = compiler.build(program, os.path.join(folder, compiler.name))
                if not build.is_accepted:
                    self.save_stuck(Stuck(compiler, program, build.report))
                    return len(program.live()), 0
                executables[compiler.name] = build.executable
            for case in cases:
                result = self.compare(program, case, executables)
                if isinstance(result, Difference):
                    mismatched.append(case)
                else:
                    self.counts[result] += 1
        for case in mismatched:
            self.investigate(program, case)
        return len(program.live()), len(cases)

    def build(self, compiler, program):
        with self.folder() as folder:
            return compiler.build(program, folder)

    def folder(self):
        return tempfile.TemporaryDirectory(dir=self.scratch, ignore_cleanup_errors=True)


def _fill(folder):
    """The files that the topic `files` starts with. Their contents are a guess from the paths it uses."""
    os.makedirs(os.path.join(folder, "folder"))
    os.makedirs(os.path.join(folder, "empty"))
    for name, contents in (("text", b"some text\n"), ("binary", b"\xff\0\xfe"), ("folder/long", b"long\n" * 4000)):
        with open(os.path.join(folder, name), "wb") as file:
            file.write(contents)
    for name, target in (("link", "text"), ("dangling", "missing"), ("loop", "loop")):
        os.symlink(target, os.path.join(folder, name))


def build_generator(rustc, path):
    """Builds `random_program` with rustc. Its source is Rust, but for a few attributes that change nothing."""
    source = os.path.join(RANDOM, "src")
    with tempfile.TemporaryDirectory() as folder:
        for parent, _, names in os.walk(source):
            for name in names:
                with open(os.path.join(parent, name)) as file:
                    text = file.read()
                marks = r"^\s*#!?\[(targets\(.*\)|total|partial|unconfined|derive\(Drop\))\]$"
                text = re.sub(marks, "", text, flags=re.M)
                inside = os.path.relpath(parent, source)
                compilers._write(os.path.join(folder, inside), {name.replace(".rt", ".rs"): text})
        words = [*rustc, "--edition=2024", "--cap-lints=allow", "-O", "-o", os.path.abspath(path), "main.rs"]
        outcome = sandbox.run(words, folder, sandbox.Limits(120, 2048 * MIB), folder, compilers.compiler_environment())
    if outcome.status != 0:
        raise SystemExit(f"error: rustc can't build random_program\n{outcome.errors.decode(errors='replace')}")


def all_topics():
    folder = os.path.join(RANDOM, "src", "topics")
    names = {name.removesuffix(".rt") for name in os.listdir(folder)}
    return sorted(names - UNSUPPORTED_TOPICS)


def load(folder):
    with open(os.path.join(folder, "program.json")) as file:
        saved = json.load(file)
    homes = tuple(programs.Home(*home) for home in saved["homes"])
    return programs.Program(saved["seed"], saved["topic"], tuple(saved["lines"]), homes), saved["case"]


def fuzz(harness):
    options = harness.options
    generator = shlex.split(options.generator) if options.generator else [os.path.join(harness.scratch, "generator")]
    if not options.generator:
        build_generator(shlex.split(options.rustc), generator[0])

    topics = [None, *all_topics()] if options.topics == "all" else options.topics.split(",")
    topics = [None if topic == "pair" else topic for topic in topics]
    if unsupported := UNSUPPORTED_TOPICS.intersection(topics):
        raise SystemExit(f"error: no support for the topic {', '.join(unsupported)}, which links foreign code")
    for seed in range(options.first, options.last + 1):
        for topic in topics:
            program = harness.generate(generator, seed, topic)
            before = len(program.live())
            lines, cases = harness.test(program)
            print(f"{program.name}: ran {cases} cases, with {lines} of {before} lines", flush=True)

    for name, count in sorted(harness.counts.items()):
        print(f"{count:8} {name}")
    return 1 if harness.counts["MISMATCHES"] else 0


def check(harness):
    """Runs a saved case again."""
    program, case = load(harness.options.case)
    for compiler in (harness.rustc, harness.rattle):
        build = harness.build(compiler, program)
        if not build.is_accepted:
            print(f"{compiler.name} refuses it:\n{build.report}")
            return 2
    difference = harness.recheck(program, case)
    if not difference:
        print("the two agree, or rustc's run settles nothing")
        return 0
    for name, outcome in (("rattle", difference.rattle), ("rustc", difference.rustc)):
        print(f"--- {name} ended with {differences.ending(outcome, name)}")
        print(outcome.output.decode(errors="replace"), end="")
    return 1


def sample(harness):
    """Compares both compilers with the checked-in program's log."""
    with open(os.path.join(RANDOM, "sample", "expected.txt"), "rb") as file:
        expected = file.read()
    texts = [compilers._read(RANDOM, f"sample/{name}.rt") for name in ("library", "app")]
    # Its header is a doc comment, which can't stand in the middle of the joined text.
    text = re.sub(r"^//.*\n", "", "".join(texts), flags=re.M)
    program = programs.parse(text, 0, None)
    status = 0
    with harness.folder() as folder:
        for compiler in (harness.rustc, harness.rattle):
            build = compiler.build(program, os.path.join(folder, compiler.name))
            if not build.is_accepted:
                result = f"refuses the sample:\n{build.report}"
            else:
                outcome = harness.execute(build.executable, program, None)
                how, output = differences.record(outcome, compiler.name)
                same = how == "status 0" and output == expected
                result = "agrees with the sample's log" if same else f"differs from the sample's log, with {how}"
            if "agrees" not in result:
                status = 1
            print(f"{compiler.name} {result}")
    return status


def parse_options(words):
    shared = argparse.ArgumentParser(add_help=False)
    shared.add_argument("--rattle", required=True, help="the compiler's command, such as build/rattle")
    shared.add_argument("--library", required=True, metavar="FOLDER", help="has core/core.rti, std/std.rti and so on")
    shared.add_argument("--rustc", default="rustc", help="its command (default: %(default)s)")
    shared.add_argument("--rattle-flags", default="", help="more flags for `rattle build`, such as -O3")
    shared.add_argument("--rustc-flags", default="", help="more flags for rustc")
    shared.add_argument("--dependencies", default="core,access,std", help="what each crate names (default: %(default)s)")
    shared.add_argument("--runner", default="", help="a command that runs its arguments in a real sandbox")
    for name, default, unit in (
        ("compile-seconds", 300, "for one build"), ("compile-memory", 4096, "MiB resident, for one build"),
        ("run-seconds", 10, "for one run"), ("run-memory", 512, "MiB resident, for one run"),
        ("run-address-space", 4096, "MiB reserved, for one process"), ("run-output", 16, "MiB, for one run"),
        ("shrink-builds", 400, "tries for one mismatch"),
    ):
        shared.add_argument(f"--{name}", type=int, default=default, help=f"{unit} (default: %(default)s)")

    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    it = commands.add_parser("fuzz", parents=[shared], help="compare random programs")
    it.add_argument("first", type=int, help="the first seed")
    it.add_argument("last", type=int, help="the last seed")
    it.add_argument("--topics", default="all", help="names from src/topics, `pair` for two crates, or `all`")
    it.add_argument("--findings", required=True, metavar="FOLDER", help="where to save what is found")
    it.add_argument("--generator", help="random_program's command (default: build it with rustc)")
    it.add_argument("--one-way", action="store_true", help="don't look for lines that only rustc accepts")
    it = commands.add_parser("check", parents=[shared], help="run a saved case again")
    it.add_argument("case", help="the case's folder")
    commands.add_parser("sample", parents=[shared], help="compare both compilers with tests/random/sample")
    it = commands.add_parser("generator", help="build random_program with rustc")
    it.add_argument("output")
    it.add_argument("--rustc", default="rustc")

    options = parser.parse_args(words)
    if options.command == "fuzz":
        os.makedirs(options.findings, exist_ok=True)
    if options.command != "generator":
        # A saved case is run again with the same settings.
        names = {action.dest: action.option_strings[0] for action in shared._actions}
        options.shared = [f"{flag}={getattr(options, name)}" for name, flag in names.items()]
    return options


def main():
    options = parse_options(sys.argv[1:])
    if options.command == "generator":
        build_generator(shlex.split(options.rustc), options.output)
        return 0
    with tempfile.TemporaryDirectory(prefix="rustc-compare-", ignore_cleanup_errors=True) as scratch:
        harness = Harness(options, scratch)
        return {"fuzz": fuzz, "check": check, "sample": sample}[options.command](harness)


if __name__ == "__main__":
    sys.exit(main())
