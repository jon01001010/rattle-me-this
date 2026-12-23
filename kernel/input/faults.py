#!/usr/bin/env python3
"""Breaks the crate input on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../queue/faults.py.

    input/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`input.dev`). Prove the crate itself first, by `bazel build //input`. A fault is in the code unless it names
another file: one in `specs/Lib.antt` changes what is claimed, and the proofs as they stand have to stop fitting. What a sequence of
bytes means is not a contract, so the two faults in that, at the end, pass, and ../reference/inputs.c finds them.
"""
import pathlib, shutil, subprocess, sys

CODE, SPECS = "src/lib.rt", "specs/Lib.antt"
FAULTS = [
    ("nothing changed", CODE, None, None),
    # The queues.
    ("a full queue takes one more", CODE, "    if ring.n >= items.len() {\n        return false;", "    if ring.n > items.len() {\n        return false;"),
    ("a queue holds one less than it has room for", CODE, "    if ring.n >= items.len() {\n        return false;", "    if ring.n + 1 >= items.len() {\n        return false;"),
    ("full is told one early", CODE, "    ring.n >= items.len()\n}", "    ring.n + 1 >= items.len()\n}"),
    ("the entry goes one place on", CODE, "let mut at = ring.head + ring.n;", "let mut at = ring.head + ring.n + 1;"),
    ("the entry goes to the front", CODE, "let mut at = ring.head + ring.n;", "let mut at = ring.head;"),
    ("the place doesn't go around the end", CODE, "    if at >= items.len() {\n        at -= items.len();\n    }\n", ""),
    ("the place goes around to the first", CODE, "        at -= items.len();\n", "        at = 0;\n"),
    ("another value is put", CODE, "    items[at] = value;", "    items[at] = value / 2;"),
    ("the entry isn't counted", CODE, "    ring.n += 1;\n", ""),
    ("the oldest is dropped when the queue is full", CODE, "    if ring.n >= items.len() {\n        return false;", "    if ring.n >= items.len() {\n        ring.n -= if ring.n > 0 { 1 } else { 0 };\n        return false;"),
    ("an entry comes out twice", CODE, "    ring.head = if next >= items.len() { 0 } else { next };\n", ""),
    ("an entry comes out and stays counted", CODE, "    ring.n -= 1;\n", ""),
    ("the newest comes out first", CODE, "    let value = items[ring.head];", "    let value = items[(ring.head + ring.n - 1) % items.len()];"),
    ("the head runs over the end", CODE, "if next >= items.len() { 0 } else { next }", "next"),
    ("the head goes around one early", CODE, "if next >= items.len() { 0 } else { next }", "if next + 1 >= items.len() { 0 } else { next }"),
    ("an empty queue gives a 0", CODE, "    if ring.n == 0 {\n        return None;", "    if ring.n == 0 {\n        return Some(0);"),
    # Reports.
    ("an event is added though nothing was pressed", CODE, "    if is {\n        put(items, ring, value);\n    }", "    put(items, ring, value);"),
    ("the wheel gives one event whatever it turned", CODE, "    while i < times {", "    while i < times && i < 1 {"),
    ("the wheel gives one event more", CODE, "    while i < times {", "    while i <= times {"),
    ("press and release are swapped", CODE, "add(items, ring, r.pressed % 2 == 1, event(1, r.x, r.y));", "add(items, ring, r.released % 2 == 1, event(1, r.x, r.y));"),
    ("the right button gives the left one's event", CODE, "event(3, r.x, r.y)", "event(1, r.x, r.y)"),
    ("the right button isn't looked at", CODE, "    add(items, ring, r.pressed / 2 % 2 == 1, event(3, r.x, r.y));\n", ""),
    ("the release comes before the press", CODE, "    add(items, ring, r.pressed % 2 == 1, event(1, r.x, r.y));\n    add(items, ring, r.released % 2 == 1, event(2, r.x, r.y));\n",
     "    add(items, ring, r.released % 2 == 1, event(2, r.x, r.y));\n    add(items, ring, r.pressed % 2 == 1, event(1, r.x, r.y));\n"),
    ("the wheel turns the other way", CODE, "add_times(items, ring, r.up, event(4, r.x, r.y));", "add_times(items, ring, r.down, event(4, r.x, r.y));"),
    ("x and y are swapped in an event", CODE, "y % 4096 * 4096 + x % 4096", "x % 4096 * 4096 + y % 4096"),
    ("a large x runs into y", CODE, "y % 4096 * 4096 + x % 4096", "y % 4096 * 4096 + x % 8192"),
    ("a report leaves y as it was", CODE, "    state[1] = r.y;\n", ""),
    ("the pointer isn't there after a report", CODE, "    state[3] = 1;\n", "    state[3] = 0;\n"),
    ("only x counts as moving", CODE, "r.x != state[0] || r.y != state[1]", "r.x != state[0]"),
    ("it is dragged whether it moved or not", CODE, "is_dragged: is_moved && r.buttons % 2 == 1", "is_dragged: r.buttons % 2 == 1"),
    ("the right button drags", CODE, "is_dragged: is_moved && r.buttons % 2 == 1", "is_dragged: is_moved && r.buttons / 2 % 2 == 1"),
    # Keys.
    ("a byte comes out one higher", CODE, "        return Made::More;\n    }\n    Made::Key(c)\n", "        return Made::More;\n    }\n    Made::Key(c / 2)\n"),
    ("`[` begins a sequence without an ESC", CODE, "    if c == 27 {\n        escape.stage = 1;\n        escape.since = now;\n        return Made::More;", "    if c == 27 || c == 91 {\n        escape.stage = 1;\n        escape.since = now;\n        return Made::More;"),
    ("a byte that isn't there makes a key", CODE, "            return Made::Nothing;", "            return Made::Key(0);"),
    ("a key that is dropped looks like no byte", CODE, "return if key == 0 { Made::More }", "return if key == 0 { Made::Nothing }"),
    ("the numbers of a sequence grow without end", CODE, "if n < 1000 { n * 10 + (c - 48) } else { n }", "n * 10 + (c - 48)"),
    # What is claimed.
    ("the claim: a queue that is full keeps the newest", SPECS, "take (length items) (inside items ring ++ more)", "drop (length more) (inside items ring ++ more)"),
    ("the claim: the ring never goes around", SPECS, "(suc place) size) (suc place) 0", "(suc place) size) (suc place) place"),
    ("the claim: a place has 13 bits", SPECS, "+ x % 4096", "+ x % 8192"),
    # Not a contract.
    ("the up arrow is the down arrow (passes: compared, not proved)", CODE, "        65 => 1,", "        65 => 2,"),
    ("ESC waits for a second (passes: compared, not proved)", CODE, "pub const WAIT: u32 = 250;", "pub const WAIT: u32 = 1000;"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "input_broken"
    bad = 0
    try:
        for name, file, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "input", copy)
            source = copy / file
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "--jobs=2", "//input_broken:input.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "input passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None or "(passes: " in name)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
