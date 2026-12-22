#!/usr/bin/env python3
"""Breaks the proven crates on purpose, in a copy, and checks that the prover refuses each broken one.

    break.py gate|clamp|registry [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`gate.dev`). Prove the crate itself first, as by `bazel build //gate`.
"""
import pathlib, shutil, subprocess, sys

KERNEL = pathlib.Path(__file__).resolve().parent
FAULTS = {"gate": [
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
], "clamp": [
    ("nothing changed", None, None),
    ("a new second doesn't start from 0", "count.calls = 0;", ""),
    ("every call starts from 0", "if count.second != second {", "if count.second != second || true {"),
    ("one call too many", "count.calls >= clamp.budget", "count.calls > clamp.budget"),
    ("one call too few", "count.calls >= clamp.budget", "count.calls + 1 >= clamp.budget"),
    ("a budget of 0 lets nothing go", " && clamp.budget != 0", ""),
    ("an open module is held too", "Level::Open => (false,", "Level::Open => (true,"),
    ("a limited one has no budget", "Level::Limited => (true,", "Level::Limited => (false,"),
    ("a held one may change another's file", "Level::Own => (true, true,", "Level::Own => (true, false,"),
    ("a hard one has no list", "Level::Hard => (true, true, true)", "Level::Hard => (true, true, false)"),
    ("a hard one gets what isn't listed", "!call.is_listed", "call.is_listed"),
    ("calls aren't counted", "count.calls += 1;", ""),
    ("calls count twice", "count.calls += 1;", "count.calls += 1; if count.calls < 9 { count.calls += 1; }"),
    ("the count can run over", "if count.calls < 4294967295 {", "if true {"),
    ("a clamped one may change clamps", "_ => false,", "_ => true,"),
    ("33 deep", "DEEPEST: u32 = 32", "DEEPEST: u32 = 33"),
    ("full, but it goes in", "        false\n    }\n}\n\n/// Comes back", "        true\n    }\n}\n\n/// Comes back"),
    ("coming back loses two", "*depth -= 1;", "*depth = 0;"),
], "registry": [
    ("nothing changed", None, None),
    ("a new module isn't fenced", "    places[slot] = Place::Fenced;\n", ""),
    ("a new module goes onto domain 1", "places[slot] = Place::Fenced", "places[slot] = Place::Domain(1)"),
    ("a new module is ready at once", "state: State::Loading, clamp, pending", "state: State::Ready, clamp, pending"),
    ("a new module is open", "state: State::Loading, clamp, pending", "state: State::Loading, clamp: Clamp { level: clamp::Level::Open, budget: 0 }, pending"),
    ("a taken name is let in", "} else if module.name == name {\n            return Added::Taken;\n        }", "}"),
    ("a used slot is given out", "if is_free(module.state) {\n            slot = m;", "if !is_free(module.state) {\n            slot = m;"),
    ("a function for no module", " || is_free(modules[owner].state)", ""),
    ("a function twice", "} else if function.owner == owner && function.name == name {\n            return Added::Taken;\n        }", "}"),
    ("a function over another", "if function.owner == NOBODY {", "if function.owner != NOBODY {"),
    ("a function for another module", "functions[slot] = Function { owner, name }", "functions[slot] = Function { owner: 0, name }"),
    ("a busy module leaves", " || modules[id].pending != 0", ""),
    ("it leaves its functions behind", "functions[i] = Function { owner: NOBODY, name: 0 };", ""),
    ("it takes another's functions along", "if functions[i].owner == id {", "if functions[i].owner >= id {"),
    ("it leaves its place behind", "    places[id] = Place::Fenced;\n", ""),
    ("its last function stays", "    while i < functions.len() {\n        if functions", "    while i + 1 < functions.len() {\n        if functions"),
    ("a dead one comes back", "State::Loading | State::Ready => {", "State::Loading | State::Ready | State::Dead => {"),
    ("being ready opens the clamp", "clamp: module.clamp", "clamp: Clamp { level: clamp::Level::Open, budget: 0 }"),
]}

crate = sys.argv[1]
FAULTS = FAULTS[crate]
copy = KERNEL / f"{crate}_broken"
bad = 0
try:
    for name, old, new in FAULTS:
        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(KERNEL / crate, copy)
        source = copy / "src/lib.rt"
        text = source.read_text()
        if old is not None:
            assert text.count(old) == 1, (name, text.count(old))
            source.write_text(text.replace(old, new))
        run = subprocess.run(["bazel", *sys.argv[2:], "run", f"//{crate}_broken:{crate}.dev"], cwd=KERNEL, capture_output=True, text=True)
        output = run.stdout + run.stderr
        passed, refused = f"{crate} passes its trial" in output, "found " in output and " error" in output
        assert passed != refused, output[-3000:]
        good = passed == (old is None)
        bad += not good
        first = next((line for line in output.splitlines() if line.startswith("error")), "")
        print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
finally:
    shutil.rmtree(copy, ignore_errors=True)
print(len(FAULTS) - bad, "as they should be,", bad, "not")
sys.exit(bad > 0)
