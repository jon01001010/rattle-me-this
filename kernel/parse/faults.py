#!/usr/bin/env python3
"""Planted faults for the parser and bytecode maker (parse/) and its numbers (literal/), in the form of ../built/faults.py:
(the crate, what the fault is, the text in src/lib.rt, what replaces it).

    parse/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

Run as a program, it breaks a copy of the crate in each way and checks that the prover refuses each broken one in FAULTS. Those in
BEYOND change what the bytes mean and nothing that is proved: the prover lets them pass, and only the comparison with NEos
(../reference/parses.c) finds them. They are here to say so.
"""
import pathlib, shutil, subprocess, sys

FAULTS = [
    ("parse", "nothing changed", None, None),
    ("literal", "nothing changed", None, None),
    # literal
    ("literal", "a digit that was kept is believed to be one", "times_ten(&mut n, if digit <= 9 { digit } else { 9 });", "times_ten(&mut n, digit);"),
    ("literal", "the sign is put on with a bit too many", "if is_below { 2147483648 + bits } else { bits }", "if is_below { 2155872257 + bits } else { bits }"),
    ("literal", "what a long number carries on is not cut down", "        carry = t / 4294967296;\n    }\n}\n\n/// Twice", "        carry = t;\n    }\n}\n\n/// Twice"),
    ("literal", "a long number has 22 pieces to go through", "fn times_ten(n: &mut [u32; 21], more: u8)\n    requires { more ≤ 9 }\n{\n    let mut carry = more as u64;\n    for i in 0..21usize {",
     "fn times_ten(n: &mut [u32; 21], more: u8)\n    requires { more ≤ 9 }\n{\n    let mut carry = more as u64;\n    for i in 0..22usize {"),
    # parse: reading
    ("parse", "the line count goes on past what 32 bits hold", "if n < 4294967295 { n + 1 } else { n }", "n + 1"),
    ("parse", "a number is cut to 32 bits by a cast", "    (n % 4294967296) as u32\n", "    n as u32\n"),
    ("parse", "a distance is taken with the end first", "if b >= a { b - a } else { 0 }", "b - a"),
    ("parse", "two names are compared past the end of the text", "if k >= text.len() || a >= text.len() - k || b >= text.len() - k {", "if a >= text.len() - k || b >= text.len() - k {"),
    ("parse", "the word after the last is read", "if i < toks.len() { toks[i] } else", "if i <= toks.len() { toks[i] } else"),
    ("parse", "a word is kept though the caller's table is full",
     "                if n < toks.len() {\n                    toks[n] = Span { at: start, end: p };",
     "                if n < WORDS {\n                    toks[n] = Span { at: start, end: p };"),
    # parse: writing
    ("parse", "a byte is written one past the room", "    if place.at >= out.len() {\n        return false;\n    }\n    out[place.at] = b;", "    if place.at > out.len() {\n        return false;\n    }\n    out[place.at] = b;"),
    ("parse", "a byte is written and the place stays", "    out[place.at] = b;\n    place.at += 1;", "    out[place.at] = b;"),
    ("parse", "a number is set in a room of under 4 bytes", "if out.len() < 4 || at > out.len() - 4 {", "if at > out.len() - 4 {"),
    ("parse", "a number is set with 3 bytes left", "if out.len() < 4 || at > out.len() - 4 {", "if out.len() < 4 || at > out.len() - 3 {"),
    ("parse", "the last byte of a number goes one further", "    out[at + 3] = (v / 16777216) as u8;", "    out[at + 4] = (v / 16777216) as u8;"),
    ("parse", "a byte of a number is not cut to a byte", "    out[at + 1] = (v / 256 % 256) as u8;", "    out[at + 1] = (v / 256) as u8;"),
    ("parse", "the calls of a function are read past the caller's table", "while j < count && j < sites.len() {", "while j < count {"),
    ("parse", "the externs are read past the caller's table", "while i < tally.externs && i < externs.len() {", "while i < tally.externs {"),
    ("parse", "the strings are written without going to the next", "            return false;\n        }\n        j += 1;\n    }\n    put_mark(out, place, 69)", "            return false;\n        }\n    }\n    put_mark(out, place, 69)"),
    ("parse", "the second time through stays on a line", "        at = end + 1;\n        line = low(up(line as usize));\n    }\n    match close(", "        at = end;\n        line = low(up(line as usize));\n    }\n    match close("),
    # parse: what is promised of the bytes
    ("parse", "a module of more than 2^31 - 1 bytes is given", "if !end(out, &mut place, text, globals, strings, tally) || place.at > MOST {", "if !end(out, &mut place, text, globals, strings, tally) {"),
    ("parse", "the first mark ends in 2", "    out[3] = 49;", "    out[3] = 50;"),
    ("parse", "the first mark is set in a room of under 4 bytes", "    if out.len() < 4 {\n        return false;\n    }\n    out[0] = 78;", "    out[0] = 78;"),
    ("parse", "the first mark is not set at the end", "    if !first_mark(out) {\n        return Err(Refused { line, why: Why::Lost });\n    }\n", ""),
    ("parse", "the marks have an X for the W", "    if !put(out, place, 87) {", "    if !put(out, place, 88) {"),
    ("parse", "the last mark ends in F", "    put_mark(out, place, 69)\n}", "    put_mark(out, place, 70)\n}"),
    # parse: the words of a line
    ("parse", "a line's words are counted past the table", "    if is_inside && n < toks.len() {\n        toks[n] = Span { at: start, end: end };\n        n += 1;\n    }\n    Some(n)", "    if is_inside && n < toks.len() {\n        toks[n] = Span { at: start, end: end };\n        n += 1;\n    }\n    Some(n + 1)"),
    # parse: two functions of one name
    ("parse", "a function is not compared with the one before it", "if is_taken(text, funcs, j, funcs[j].name) {", "if j > 0 && is_taken(text, funcs, j - 1, funcs[j].name) {"),
    ("parse", "two names of which one is longer are the same", "    if a.end - a.at != b.end - b.at {\n        return false;\n    }\n", ""),
    ("parse", "names are compared but for their last letter", "    while k < a.end - a.at {\n        if at_or_0", "    while k + 1 < a.end - a.at {\n        if at_or_0"),
    ("parse", "the search for two of one name ends one early", "    while j < n {\n        if is_taken", "    while j + 1 < n {\n        if is_taken"),
    ("parse", "the last mark is left out", "    put_mark(out, place, 69)\n}", "    true\n}"),
]

BEYOND = [
    ("parse", "the words of a line past the table are left out, and nobody is told", "            if n >= toks.len() {\n                return None;", "            if n >= toks.len() {\n                return Some(n);"),
    ("parse", "a number is written with its second byte first", "    out[at] = (v % 256) as u8;", "    out[at] = (v / 256 % 256) as u8;"),
    ("literal", "a negative real number loses its sign", "if is_below { 2147483648 + bits } else { bits }", "if is_below { bits } else { bits }"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    bad = 0
    copies = [kernel / "parse_broken", kernel / "literal_broken"]
    try:
        for should_pass, faults in ((False, FAULTS), (True, BEYOND)):
            for crate, name, old, new in faults:
                copy = kernel / (crate + "_broken")
                shutil.rmtree(copy, ignore_errors=True)
                shutil.copytree(kernel / crate, copy, ignore=shutil.ignore_patterns("faults.py", "__pycache__"))
                source = copy / "src/lib.rt"
                text = source.read_text()
                if old is not None:
                    assert text.count(old) == 1, (name, text.count(old))
                    source.write_text(text.replace(old, new))
                run = subprocess.run(["bazel", *sys.argv[1:], "run", "--jobs=2", f"//{crate}_broken:{crate}.dev"], cwd=kernel, capture_output=True, text=True)
                output = run.stdout + run.stderr
                passed, refused = crate + " passes its trial" in output, "found " in output and " error" in output
                assert passed != refused, output[-3000:]
                good = passed == (old is None or should_pass)
                bad += not good
                first = next((line for line in output.splitlines() if line.startswith("error")), "")
                print("ok    " if good else "WRONG ", "passes " if passed else "refused", crate + ":", name, "|", first[:110], flush=True)
                shutil.rmtree(copy, ignore_errors=True)
    finally:
        for copy in copies:
            shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) + len(BEYOND) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
