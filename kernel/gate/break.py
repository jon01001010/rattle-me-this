#!/usr/bin/env python3
"""Breaks the gate on purpose, in a copy, and checks that the prover refuses each broken one.

    break.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`gate.dev`). Prove the gate itself first, by `bazel build //gate`.
"""
import pathlib, shutil, subprocess, sys

KERNEL = pathlib.Path(__file__).resolve().parent.parent
FAULTS = [
    ("nothing changed", None, None),
    ("a new module goes straight onto domain 1", "places[id] = Place::Fenced", "places[id] = Place::Domain(1)"),
    ("accepting does nothing", "places[id] = Place::Domain(domain);", ""),
    ("accepting uses another domain", "places[id] = Place::Domain(domain)", "places[id] = Place::Domain(domain / 2)"),
    ("accepting moves module 0 too", "places[id] = Place::Domain(domain);", "places[id] = Place::Domain(domain); places[0] = Place::Domain(domain);"),
    ("any domain will do", "if its == domain {", "if its == its {"),
    ("only other domains", "if its == domain {", "if its != domain {"),
    ("the name isn't compared", "function.name == name && ", ""),
    ("the first function is skipped", "let mut i = 0;", "let mut i = 1;"),
    ("it answers with the next function", "found = Found::One(i);", "found = Found::One(i + 1);"),
    ("it never finds anything", "found = Found::One(i);", ""),
    ("of two with one name it takes the first", "return Found::Several;", "return found;"),
    ("of two with one name it takes the last", "if let Found::One(_) = found {\n                        return Found::Several;\n                    }", ""),
    ("one function is already too many", "if let Found::One(_) = found {", "if let Found::Nothing = found {"),
    ("a fenced caller gets function 0", "] else {\n        return Found::Nothing;", "] else {\n        return Found::One(0);"),
    ("a caller that doesn't exist gets function 0", "places.len() {\n        return Found::Nothing;", "places.len() {\n        return Found::One(0);"),
    ("the caller's place isn't checked to exist", "caller >= places.len()", "caller > places.len()"),
    ("the owner's place isn't checked to exist", " && function.owner < places.len()", ""),
    ("the last function is skipped", "i < functions.len()", "i + 1 < functions.len()"),
]

copy = KERNEL / "gate_broken"
bad = 0
try:
    for name, old, new in FAULTS:
        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(KERNEL / "gate", copy)
        source = copy / "src/lib.rt"
        text = source.read_text()
        if old is not None:
            assert text.count(old) == 1, (name, text.count(old))
            source.write_text(text.replace(old, new))
        run = subprocess.run(["bazel", *sys.argv[1:], "run", "//gate_broken:gate.dev"], cwd=KERNEL, capture_output=True, text=True)
        output = run.stdout + run.stderr
        passed, refused = "gate passes its trial" in output, "found " in output and " error" in output
        assert passed != refused, output[-3000:]
        good = passed == (old is None)
        bad += not good
        first = next((line for line in output.splitlines() if line.startswith("error")), "")
        print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
finally:
    shutil.rmtree(copy, ignore_errors=True)
print(len(FAULTS) - bad, "as they should be,", bad, "not")
sys.exit(bad > 0)
