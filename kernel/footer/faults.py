#!/usr/bin/env python3
"""Breaks the footer on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../queue/faults.py.

    footer/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`footer.dev`). Prove the crate itself first, by `bazel build //footer`. A fault is in the code unless it names
another file: one in `specs/Lib.antt` changes what is claimed, and the proofs as they stand have to stop fitting.
"""
import pathlib, shutil, subprocess, sys

CODE, SPECS = "src/lib.rt", "specs/Lib.antt"
FAULTS = [
    ("nothing changed", CODE, None, None),
    # Lines, keys and values in the text.
    ("a byte behind the end is a newline", CODE, "if i < text.len() { text[i] } else { 0 }", "if i < text.len() { text[i] } else { 10 }"),
    ("a line ends at the text's end and not at its newline", CODE, "if text[i] == c || text[i] == 10 {", "if text[i] == c {"),
    ("two texts are the same if they are as long", CODE, "        if a[i] != b[i] {\n            return false;\n        }\n", ""),
    ("two texts are the same if one begins with the other", CODE, "    if a.len() != b.len() {\n        return false;\n    }\n    let mut i = 0;\n    while i < a.len() {",
     "    let mut i = 0;\n    while i < a.len() && i < b.len() {"),
    ("one slash makes a comment", CODE, "byte(text, at) == 47 && byte(text, at + 1) == 47", "byte(text, at) == 47"),
    ("a key may be longer than 23 bytes", CODE, "if colon - start >= KEY {", "if colon - start > KEY {"),
    ("a key may be empty", CODE, "    if colon <= start {\n        return None;\n    }\n", ""),
    ("the key ends one byte early", CODE, "Some(Place { start, end: colon })", "Some(Place { start, end: colon - 1 })"),
    ("a line without a colon is a key", CODE, "    if byte(text, colon) != 58 {\n        return None;\n    }\n", ""),
    ("the search goes on behind a line that is no comment", CODE, "    'lines: while is_comment(text, at) {\n        let found = says(text, at, key);", "    'lines: while at < text.len() {\n        if !is_comment(text, at) { at = until(text, 10, at) + 1; continue; }\n        let found = says(text, at, key);"),
    ("the search looks at the first line only", CODE, "        let found = says(text, at, key);\n        if found.is_some() {\n            return found;\n        }\n", "        return says(text, at, key);\n"),
    ("the value begins at the colon", CODE, "after_blanks(text, colon + 1)", "after_blanks(text, colon)"),
    ("the value keeps the blanks at its end", CODE, "Place { start, end: trimmed(text, start, end) }", "Place { start, end }"),
    ("the value runs to the end of the text", CODE, "    let end = until(text, 10, start);\n    Place {", "    let end = text.len();\n    Place {"),
    ("a carriage return stays at the value's end", CODE, "text[i - 1] != 32 && text[i - 1] != 13", "text[i - 1] != 32"),
    ("the copy leaves the last byte out", CODE, "        to[i] = from[i];", "        if i + 1 < n { to[i] = from[i]; }"),
    # Which value it is.
    ("another module's values are looked through", CODE, "    let row = who * ROOM;\n", "    let row = 0;\n"),
    ("the next module's place is one too early", CODE, "    let row = who * ROOM;\n", "    let row = who * (ROOM - 1);\n"),
    ("the last place that is in use isn't looked at", CODE, "    let mut j = 0;\n    while j < n {", "    let mut j = 0;\n    while j + 1 < n {"),
    ("the text goes before what was set", CODE, "    if let Some(p) = mine(sets, counts, who, key) {\n        return Some(front(&sets[p].value, sets[p].value_len));\n    }\n    match find",
     "    if find(text, until(text, 10, foot) + 1, key).is_none() {\n    if let Some(p) = mine(sets, counts, who, key) {\n        return Some(front(&sets[p].value, sets[p].value_len));\n    }\n    }\n    match find"),
    ("the footer begins at the start of the text", CODE, "    match find(text, until(text, 10, foot) + 1, key) {", "    match find(text, 0, key) {"),
    ("the footer begins at its own first line", CODE, "    match find(text, until(text, 10, foot) + 1, key) {", "    match find(text, foot, key) {"),
    ("a value has one byte more than it may", CODE, "Some(front(&text[place.start..place.end], VALUE))", "Some(front(&text[place.start..place.end], VALUE + 1))"),
    ("a footer without the key has an empty value", CODE, "            Some(front(&text[place.start..place.end], VALUE))\n        }\n        None => None,", "            Some(front(&text[place.start..place.end], VALUE))\n        }\n        None => Some(&[]),"),
    # Setting.
    ("a value is set for the first module", CODE, "    sets[who * ROOM + n] = e;", "    sets[n] = e;"),
    ("a new value goes over the last one", CODE, "    if n >= ROOM {\n        return false;\n    }\n    sets[who * ROOM + n] = e;", "    if n >= ROOM || n == 0 {\n        return false;\n    }\n    sets[who * ROOM + n - 1] = e;"),
    ("a module's places run into the next one's", CODE, "    if n >= ROOM {", "    if n > ROOM {"),
    ("the count of places stays", CODE, "    counts[who] = n + 1;\n", ""),
    ("the same key gets a second place", CODE, "    if let Some(p) = found {\n        sets[p] = e;\n        return true;\n    }\n", ""),
    ("a full table is told as done", CODE, "    if put(sets, counts, who, key, value, false) { Did::Done } else { Did::Full }", "    put(sets, counts, who, key, value, false);\n    Did::Done"),
    ("setting never sets", CODE, "    if put(sets, counts, who, key, value, false) { Did::Done } else { Did::Full }", "    Did::Full"),
    ("a value that a module set counts as a default", CODE, "    if put(sets, counts, who, key, value, false) {", "    if put(sets, counts, who, key, value, true) {"),
    ("a default counts as set by a module", CODE, "    if put(sets, counts, who, key, value, true) {", "    if put(sets, counts, who, key, value, false) {"),
    ("a default goes over what a module set", CODE, "        if !sets[p].is_default {\n            return Did::Nothing;\n        }\n", ""),
    ("a default goes over what the text says", CODE, "    } else if find(text, until(text, 10, foot) + 1, key).is_some() {\n        return Did::Nothing;\n    }\n", "    }\n"),
    ("a default is never given", CODE, "    if put(sets, counts, who, key, value, true) { Did::Done } else { Did::Full }", "    Did::Nothing"),
    # The keys by number.
    ("the key by number is another module's", CODE, "        let e = &sets[who * ROOM + j];", "        let e = &sets[j];"),
    ("the key by number is one line too far", CODE, "            if seen == index {\n                return Item::Key(copy(&text[place.start..place.end], out));", "            if seen == index {\n                return Item::Key(copy(&text[place.start..place.end + 1], out));"),
    ("more keys are counted than were asked for", CODE, "    Item::Past(seen)\n}", "    Item::Past(index + 1)\n}"),
    # The hardware.
    ("f is no hex digit", CODE, "if c >= 97 && c <= 102 {", "if c >= 97 && c <= 101 {"),
    ("A is worth 11", CODE, "if c >= 65 && c <= 70 { c - 55 }", "if c >= 65 && c <= 70 { c - 54 }"),
    ("a number too large for 32 bits wraps", CODE, "if next > 4294967295 { 4294967295 } else { next as u32 }", "(next % 4294967296) as u32"),
    ("the numbers are decimal", CODE, "        v = more(16, v, d);", "        v = more(10, v, d);"),
    ("any byte may stand between two numbers", CODE, "        if d >= 16 {\n            return n;\n        }\n        let read", "        if d >= 16 {\n            i = at + 1;\n            continue;\n        }\n        let read"),
    ("the second number of a range is the first again", CODE, "end: numbers[i + 1] }", "end: numbers[i] }"),
    ("the ranges overlap", CODE, "        n += 1;\n        i += 2;", "        n += 1;\n        i += 1;"),
    ("a range is made of one number", CODE, "        if numbers.len() - i < 2 {\n            return n;\n        }\n", "        if numbers.len() - i < 2 {\n            if numbers.len() - i == 1 { out[n] = Range { start: numbers[i], end: numbers[i] }; return n + 1; }\n            return n;\n        }\n"),
    ("the step of a group is its count", CODE, "step: numbers[i + 1], count: numbers[i + 2]", "step: numbers[i + 2], count: numbers[i + 1]"),
    ("one more range is given than was read", CODE, "    Grant { mmio, mmio_n, regs,", "    Grant { mmio, mmio_n: 8, regs,"),
    ("the last range is left out", CODE, "    Grant { mmio, mmio_n, regs,", "    Grant { mmio, mmio_n: if mmio_n > 0 { mmio_n - 1 } else { 0 }, regs,"),
    ("the ranges come from another key", CODE, 'who, b"mmio")', 'who, b"dma_regs")'),
    ("the ranges come from another module", CODE, 'stands(text, foot, sets, counts, who, b"mmio")', 'stands(text, foot, sets, counts, 0, b"mmio")'),
    ("the firmware's tags come from the registers", CODE, 'who, b"fw_tags")', 'who, b"mmio")'),
    ("an empty `dma` gives an area", CODE, "if most.is_empty() { None } else", "if most.is_empty() { Some(1048576) } else"),
    # What is claimed.
    ("the claim: a set changes nothing for this module at all", SPECS, "(w ≢ who) ⊎ (k ≢ key) →\n    ((bytes", "(w ≢ who) ⊎ (w ≡ who) →\n    ((bytes"),
    ("the claim: the footer begins at its own first line", SPECS, "first_line text foot = line_end text foot + 1", "first_line text foot = foot"),
    ("the claim: twelve numbers make the ranges", SPECS, "take 8 (ranges (take 16 (hex bytes)))", "take 8 (ranges (take 12 (hex bytes)))"),
    ("the claim: a set key goes before nothing", SPECS, "Has text foot sets counts who key bytes =\n    ((p : ℕ)", "Has text foot sets counts who key bytes =\n    (Unwritten text (first_line text foot) key × (p : ℕ)"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "footer_broken"
    bad = 0
    try:
        for name, file, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "footer", copy)
            source = copy / file
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "--jobs=2", "//footer_broken:footer.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "footer passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
