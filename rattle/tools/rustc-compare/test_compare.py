#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Tests the harness with rustc and a fake `rattle`. It takes about ten minutes, and runs generated programs."""

import io
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import redirect_stdout

import compare
import compilers
import differences
import programs
import sandbox

HERE = os.path.dirname(os.path.abspath(__file__))
FAKE = f"{sys.executable} {HERE}/fake_rattle.py"


def outcome(status, output=b"", errors=b""):
    return sandbox.Outcome(status, output, errors)


class Lines(unittest.TestCase):
    def program(self, text):
        lines = tuple(text.split("\n"))
        return programs.Program(0, "numbers", lines, tuple(programs.Home("app", 1) for _ in lines))

    def test_blocks_keep_brackets_balanced(self):
        text = "\n".join([
            "mod a { fn f() {",  # 0
            "let s = \"{ \\\" (\"; let c = '{';",  # 1
            "if x {",  # 2
            "g::<'a>(); // {",  # 3
            "} else {",  # 4
            "h(r#\"}\"#); /* } */",  # 5
            "}",  # 6
            "} }",  # 7
        ])
        found = programs.blocks(self.program(text))
        self.assertEqual(found, [(0, 7), (1, 1), (2, 6), (3, 3), (5, 5)])
        self.assertEqual(programs.block_of(found, 4), (2, 6))
        self.assertEqual(programs.block_of(found, 7), (0, 7))

    def test_a_literal_over_two_lines_keeps_the_count_of_lines(self):
        self.assertEqual(programs.blocks(self.program('f("a\nb");\ng();')), [(0, 1), (2, 2)])

    def test_topics_are_split_between_crates(self):
        text = "pub mod part7 { \nconst A: u8 = 1;\n} \nmod case7 { pub fn run() { \n} }\nmod part9 { \n} "
        program = programs.parse(text, 1, "numbers")
        crates = [home.crate for home in program.homes]
        self.assertEqual(crates, ["library"] * 3 + ["app"] * 4)
        self.assertEqual(program.cases(), [7])
        self.assertEqual(program.only(9).live(), [5, 6])
        files = program.sources(twin=False)
        # An error's line has to lead back to the program's.
        self.assertEqual(files["library.rt"].split("\n")[programs.PROLOGUE + 1], "const A: u8 = 1;")
        self.assertEqual(files["app.rt"].split("\n")[programs.PROLOGUE + 5], "mod part9 { ")
        self.assertIn("dialect(Rust)", files["app.rt"])
        self.assertNotIn("dialect(Rust)", program.sources(twin=True)["app.rs"])

    def test_twins(self):
        self.assertEqual(programs.spell_twin("a! { } // twin: b! { }", "threads"), "b! { }")
        self.assertEqual(programs.spell_twin("#[derive(Clone, Drop)] struct S;", None), "#[derive(Clone)] struct S;")
        self.assertEqual(programs.spell_twin("fn f<T: Drop, U: T + Drop>()", None), "fn f<T: , U: T>()")
        self.assertEqual(programs.spell_twin("<T as Drop>::drop; mem::Drop", None), "<T as Drop>::drop; mem::Drop")
        self.assertEqual(
            programs.spell_twin("pub impl Eq for P as A {} pub impl<T: Ord> Ord for T as R { }", "named"),
            "impl Eq for A {} impl<T: Ord> Ord for R<T> { }",
        )


class Judging(unittest.TestCase):
    def test_panics_are_alike(self):
        rattle, rustc = outcome(-4, b"a\nunfinished"), outcome(-6, b"a\n")
        self.assertEqual(differences.record(rattle, "rattle"), differences.record(rustc, "rustc"))
        self.assertNotEqual(differences.record(outcome(0, b"a"), "rattle"), differences.record(outcome(0), "rustc"))
        self.assertEqual(differences.ending(outcome(-5), "rattle"), "a stack overflow")
        overflowed = outcome(-6, errors=b"thread 'main' has overflowed its stack")
        self.assertEqual(differences.ending(overflowed, "rustc"), "a stack overflow")

    def test_rules_are_narrow(self):
        text = "#[derive(PartialEq, Eq, PartialOrd)] #[derive(Ord)] struct S(Loud);"
        left, right = outcome(0, b"cmp #1 #2\n"), outcome(0, b"partial_cmp #1 #2\n")
        self.assertEqual(differences.documented(text, left, right).name, "derived partial_cmp calls cmp")
        self.assertIsNone(differences.documented(text, outcome(0, b"cmp #1 #3\n"), right))
        self.assertIsNone(differences.documented("struct S;", left, right))
        # No rule explains another ending.
        self.assertIsNone(differences.documented("a.zip(b)", outcome(0), outcome(-6)))

    def test_rattle_errors(self):
        report = "error: no such name\n  --> app.rt:12:5\n   |\n12 | f(); --> x\n   | ^\n\nfound 1 error\n"
        build = compilers._judge(outcome(1, errors=report.encode()), compilers._rattle_errors(report))
        self.assertEqual(build.refused, {12 - programs.PROLOGUE - 1: "no such name"})
        self.assertFalse(build.is_broken)
        self.assertTrue(compilers._judge(outcome(-4), []).is_broken)
        self.assertTrue(compilers._judge(outcome(1), [("support.rt", 9, "")]).is_broken)


class Limits(unittest.TestCase):
    def run_python(self, code, **limits):
        settings = {"seconds": 20, "resident_bytes": 200 << 20, "file_bytes": 1 << 20} | limits
        with tempfile.TemporaryDirectory() as folder:
            return sandbox.run([sys.executable, "-c", code], folder, sandbox.Limits(**settings), folder)

    def test_limits(self):
        self.assertEqual(self.run_python("print('a')").output, b"a\n")
        self.assertEqual(self.run_python("while True: pass", seconds=0.5).limit, "time")
        self.assertEqual(self.run_python("while True: print('a' * 1000)").limit, "output")
        hoard = "import time; a = bytearray(300 << 20)\nfor i in range(0, len(a), 4096): a[i] = 1\ntime.sleep(20)"
        self.assertEqual(self.run_python(hoard).limit, "memory")
        self.assertNotEqual(self.run_python(hoard, address_bytes=100 << 20).status, 0)

    def test_what_is_left_running_dies(self):
        code = "import os, time\npid = os.fork()\nif pid: print(pid)\nelse: time.sleep(60)"
        child = int(self.run_python(code).output)
        for _ in range(100):
            try:
                with open(f"/proc/{child}/stat") as file:
                    # A dead one may wait to be reaped.
                    if file.read().rpartition(")")[2].split()[0] == "Z":
                        return
            except (FileNotFoundError, ProcessLookupError):
                return
            time.sleep(0.05)
        self.fail("the child still runs")


class Whole(unittest.TestCase):
    """Runs the script on generated programs, with rustc behind both names."""

    @classmethod
    def setUpClass(cls):
        cls.scratch = tempfile.TemporaryDirectory()
        cls.generator = os.path.join(cls.scratch.name, "generator")
        compare.build_generator(["rustc"], cls.generator)

    @classmethod
    def tearDownClass(cls):
        cls.scratch.cleanup()

    def fuzz(self, topic, fake="", seed="1", flags=()):
        self.findings = tempfile.mkdtemp(dir=self.scratch.name)
        words = [
            "fuzz", seed, seed, f"--topics={topic}", f"--findings={self.findings}", f"--generator={self.generator}",
            f"--rattle={FAKE} {fake}", "--library=/none", *flags,
        ]
        with tempfile.TemporaryDirectory(dir=self.scratch.name) as scratch, redirect_stdout(io.StringIO()):
            harness = compare.Harness(compare.parse_options(words), scratch)
            status = compare.fuzz(harness)
        return status, harness.counts, sorted(os.listdir(self.findings))

    def acceptance(self):
        with open(os.path.join(self.findings, "acceptance.jsonl")) as file:
            return [json.loads(line) for line in file]

    def test_the_sample_matches_its_log(self):
        # The log came from neither rustc nor this harness, so this checks how `Drop` and `base.rt` are spelled.
        words = [sys.executable, f"{HERE}/compare.py", "sample", f"--rattle={FAKE}", "--library=/none"]
        result = subprocess.run(words, capture_output=True, text=True)
        self.assertEqual(result.stdout.count("agrees with the sample's log"), 2, result.stdout)
        self.assertEqual(result.returncode, 0)

    def test_equal_compilers_agree(self):
        status, counts, found = self.fuzz("pair,numbers", flags=["--one-way"])
        self.assertEqual((status, found), (0, []))
        self.assertGreater(counts["cases that agree"], 90)

    def test_a_planted_miscompilation_is_found_and_shrunk(self):
        status, counts, found = self.fuzz("numbers", "--plant '.wrapping_sub(=>.wrapping_add('", flags=["--one-way"])
        self.assertEqual(status, 1)
        self.assertEqual(counts["MISMATCHES"], len(found))
        self.assertTrue(found)
        for name in found:
            folder = os.path.join(self.findings, name)
            program, _ = compare.load(folder)
            self.assertIn(".wrapping_sub(", program.text())
            self.assertLessEqual(len(program.live()), 8, program.text())
        # The saved command finds it again, and a sound compiler doesn't have it.
        again = subprocess.run([os.path.join(folder, "rerun.sh")], capture_output=True, text=True)
        self.assertEqual(again.returncode, 1, again.stdout + again.stderr)
        words = [sys.executable, f"{HERE}/compare.py", "check", folder, f"--rattle={FAKE}", "--library=/none"]
        self.assertEqual(subprocess.run(words, capture_output=True).returncode, 0)

    def test_a_planted_miscompilation_in_two_crates(self):
        status, _, found = self.fuzz("pair", "--plant 'Loud(10=>Loud(20'", seed="3", flags=["--one-way"])
        self.assertEqual((status, found), (1, ["pair-3"]))
        program, case = compare.load(os.path.join(self.findings, "pair-3"))
        self.assertIsNone(case)
        self.assertLess(len(program.live()), 60, program.text())

    def test_lines_that_one_side_refuses(self):
        # `--accept` stands for a hole in Rattle's checks: rustc refuses a name that no line defines.
        fake = "--refuse 'swap_bytes|leading_zeros' --accept '^show.&(L|M|G::<L>).*;$'"
        status, counts, _ = self.fuzz("numbers", fake)
        entries = self.acceptance()
        refused = [it for it in entries if it["accepted_by"] == "rustc"]
        self.assertTrue(refused)
        for it in refused:
            self.assertRegex(it["text"], "swap_bytes|leading_zeros")
            self.assertEqual(it["message"], "the fake compiler refuses this")
        accepted = [it for it in entries if it["accepted_by"] == "rattle"]
        self.assertTrue(accepted)
        for it in accepted:
            self.assertRegex(it["text"], "^show")
        self.assertEqual(status, 0)
        self.assertGreater(counts["cases that agree"], 90)

    def test_a_crash_is_saved(self):
        status, counts, found = self.fuzz("numbers", "--crash 'mod case'", flags=["--one-way"])
        self.assertEqual(found, ["numbers-1-rattle-stuck"])
        with open(os.path.join(self.findings, found[0], "report.txt")) as file:
            self.assertIn("died of signal 4", file.read())

    def test_a_documented_difference_is_counted(self):
        _, counts, found = self.fuzz("named", "--plant '.zip(y)=>.zip(x)'", seed="3", flags=["--one-way"])
        self.assertTrue([name for name in counts if name.startswith("documented: zip")], counts)
        self.assertEqual(counts["MISMATCHES"], len(found))


if __name__ == "__main__":
    unittest.main()
