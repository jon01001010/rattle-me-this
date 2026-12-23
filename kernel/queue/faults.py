#!/usr/bin/env python3
"""Breaks the queue on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../whole/faults.py.

    queue/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`queue.dev`). Prove the crate itself first, by `bazel build //queue`. A fault is in the code unless it names
another file: one in `specs/Lib.antt` or `proofs/Lib.antt` changes what is claimed, and the proofs as they stand have to stop fitting.
"""
import pathlib, shutil, subprocess, sys

CODE, SPECS, PROOFS = "src/lib.rt", "specs/Lib.antt", "proofs/Lib.antt"
FULL = "    if tail.wrapping_sub(head_seen) >= SIZE {\n        return None;\n    }\n"
WRITE = "    ring[(tail % SIZE) as usize] = value;\n"
EMPTY = "    if head == tail_seen {\n        return Taken::Nothing;\n    }\n"
READ = "Taken::Entry(ring[(head % SIZE) as usize], head.wrapping_add(1))"
FAULTS = [
    ("nothing changed", CODE, None, None),
    # The writer.
    ("a full ring takes one more", CODE, "wrapping_sub(head_seen) >= SIZE", "wrapping_sub(head_seen) > SIZE"),
    ("the writer never looks whether the ring is full", CODE, FULL, ""),
    ("full is told from the counters the wrong way round", CODE, "tail.wrapping_sub(head_seen) >= SIZE", "head_seen.wrapping_sub(tail) >= SIZE"),
    ("full is told by a subtraction that doesn't wrap", CODE, "tail.wrapping_sub(head_seen) >= SIZE", "tail - head_seen >= SIZE"),
    ("full is told by comparing the counters", CODE, "tail.wrapping_sub(head_seen) >= SIZE", "tail >= head_seen + SIZE"),
    ("a ring half full counts as full", CODE, "wrapping_sub(head_seen) >= SIZE", "wrapping_sub(head_seen) >= SIZE / 2"),
    ("the entry is written one place on", CODE, WRITE, "    ring[((tail + 1) % SIZE) as usize] = value;\n"),
    ("the entry is written where the reader reads", CODE, WRITE, "    ring[(head_seen % SIZE) as usize] = value;\n"),
    ("the entry is written at the first place", CODE, WRITE, "    ring[0] = value;\n"),
    ("the place is taken from 10 bits of the counter", CODE, WRITE, "    ring[(tail % 1024) as usize] = value;\n"),
    ("the place is taken from 8 bits of the counter", CODE, WRITE, "    ring[(tail % 256) as usize] = value;\n"),
    ("the place is the counter itself", CODE, WRITE, "    ring[tail as usize] = value;\n"),
    ("another value is written", CODE, WRITE, "    ring[(tail % SIZE) as usize] = 0;\n"),
    ("nothing is written", CODE, WRITE, ""),
    ("a second entry is written too", CODE, WRITE, WRITE + "    ring[0] = value;\n"),
    ("the entry before is cleared", CODE, WRITE, WRITE + "    ring[(tail.wrapping_sub(1) % SIZE) as usize] = 0;\n"),
    ("a full ring is written all the same", CODE, "wrapping_sub(head_seen) >= SIZE {\n", "wrapping_sub(head_seen) >= SIZE {\n        ring[(tail % SIZE) as usize] = value;\n"),
    ("the tail goes on by two", CODE, "Some(tail.wrapping_add(1))", "Some(tail.wrapping_add(2))"),
    ("the tail stays", CODE, "Some(tail.wrapping_add(1))", "Some(tail)"),
    ("the tail goes back", CODE, "Some(tail.wrapping_add(1))", "Some(tail.wrapping_sub(1))"),
    ("the tail goes on without wrapping", CODE, "Some(tail.wrapping_add(1))", "Some(tail + 1)"),
    ("the tail wraps at the ring's size", CODE, "Some(tail.wrapping_add(1))", "Some((tail + 1) % SIZE)"),
    ("the writer gives the head back", CODE, "Some(tail.wrapping_add(1))", "Some(head_seen.wrapping_add(1))"),
    # The reader.
    ("the reader never looks whether anything waits", CODE, EMPTY, ""),
    ("the reader takes when nothing waits, and not when something does", CODE, "if head == tail_seen {", "if head != tail_seen {"),
    ("empty is told by comparing the counters", CODE, "if head == tail_seen {", "if head >= tail_seen {"),
    ("the entry is read where the writer writes", CODE, "ring[(head % SIZE) as usize]", "ring[(tail_seen % SIZE) as usize]"),
    ("the entry is read one place on", CODE, "ring[(head % SIZE) as usize]", "ring[((head + 1) % SIZE) as usize]"),
    ("the newest entry is read", CODE, "ring[(head % SIZE) as usize]", "ring[(tail_seen.wrapping_sub(1) % SIZE) as usize]"),
    ("the first place is read", CODE, "ring[(head % SIZE) as usize]", "ring[0]"),
    ("the reader's place is taken from 10 bits", CODE, "ring[(head % SIZE) as usize]", "ring[(head % 1024) as usize]"),
    ("the reader's place is taken from 8 bits", CODE, "ring[(head % SIZE) as usize]", "ring[(head % 256) as usize]"),
    ("the head goes on by two", CODE, READ, READ.replace("add(1)", "add(2)")),
    ("the head stays", CODE, READ, READ.replace("head.wrapping_add(1)", "head")),
    ("the head goes on without wrapping", CODE, READ, READ.replace("head.wrapping_add(1)", "head + 1")),
    ("the head jumps to the tail", CODE, READ, READ.replace("head.wrapping_add(1)", "tail_seen")),
    ("another value is given than the one read", CODE, READ, READ.replace("ring[(head % SIZE) as usize]", "ring[(head % SIZE) as usize] / 2")),
    # The count and the size.
    ("the count is taken the wrong way round", CODE, "    tail.wrapping_sub(head)\n", "    head.wrapping_sub(tail)\n"),
    ("the count doesn't wrap", CODE, "    tail.wrapping_sub(head)\n", "    tail - head\n"),
    ("the ring counts as 256 long", CODE, "pub const SIZE: u32 = 512;", "pub const SIZE: u32 = 256;"),
    ("the ring counts as 1024 long", CODE, "pub const SIZE: u32 = 512;", "pub const SIZE: u32 = 1024;"),
    ("the ring may have any length", CODE, "    requires { length ring.old ≡ 512 }\n", ""),
    ("the reader's ring may have any length", CODE, "    requires { length ring.now ≡ 512 }\n", ""),
    # What is claimed.
    ("put claims that the new entry is first in line", CODE, "specs.inside ring.old head tail ++ [ value ])", "value ∷ specs.inside ring.old head tail)"),
    ("take claims that it gave the last in line", CODE, "v ∷ specs.inside ring.now h tail)", "specs.inside ring.now h tail ++ [ v ])"),
    ("put claims it for any head at all", CODE, " → specs.Behind head_seen head tail →\n", " →\n"),
    ("take claims it for any tail at all", CODE, " → specs.Ahead tail_seen head tail →\n", " →\n"),
    ("put claims another place", CODE, "set ring.old (specs.slot tail) value", "set ring.old (specs.slot head_seen) value"),
    ("put claims that a refusal means an empty ring", CODE, "(512 ≤ specs.count head_seen tail) × (ring.new ≡ ring.old)", "(specs.count head_seen tail ≡ 0) × (ring.new ≡ ring.old)"),
    ("take claims that it never finds nothing", CODE, "result ≡ types.Nothing → head ≡ tail_seen", "result ≡ types.Nothing → head ≢ tail_seen"),
    ("a place is 8 bits of the counter", SPECS, "slot i = i % 512", "slot i = i % 256"),
    ("a counter has 31 bits", SPECS, "count head tail = (tail + 4294967296 - head) % 4294967296", "count head tail = (tail + 2147483648 - head) % 2147483648"),
    ("a counter never wraps", SPECS, "next i = (i + 1) % 4294967296", "next i = i + 1"),
    ("the entries are listed from the newest", SPECS, "get_or ring (place % 512) 0 ∷ window ring (suc place) n", "window ring (suc place) n ++ [ get_or ring (place % 512) 0 ]"),
    ("the writer's view may be anywhere", SPECS, "(count seen head + count head tail ≡ count seen tail) × (count seen tail ≤ 512)", "(count seen head ≤ 512) × (count seen tail ≤ 512)"),
    ("the writer's view may be ahead of the head", SPECS, "count seen head + count head tail ≡ count seen tail", "count head seen + count seen tail ≡ count head tail"),
    ("the reader's view may be anywhere", SPECS, "Ahead seen head tail = (seen < 4294967296) × (count head seen ≤ count head tail)", "Ahead seen head tail = (seen < 4294967296) × (count head seen ≤ 512)"),
    ("513 may wait", SPECS, "(tail < 4294967296) × (count head tail ≤ 512)", "(tail < 4294967296) × (count head tail ≤ 513)"),
    ("the writer goes on when the ring is full as it saw it", PROOFS, "Behind seen head tail → count seen tail < 512 →\n    Sound (set", "Behind seen head tail → count seen tail ≤ 512 →\n    Sound (set"),
    ("the reader goes on whatever it saw", PROOFS, "Ahead seen head tail → head ≢ seen →\n    Sound ring (next head)", "Ahead seen head tail → seen ≢ tail + 1 →\n    Sound ring (next head)"),
    # The two cores at once.
    ("in the model, the writer fills a full ring", SPECS, "cond (ltb (count seen s.tail) 512) (record s { ring", "cond (ltb (count seen s.tail) 513) (record s { ring"),
    ("in the model, the writer looks at the true head again when it fills", SPECS, "cond (ltb (count seen s.tail) 512) (record s { ring", "cond (ltb (count s.tail seen) 512) (record s { ring"),
    ("in the model, the writer fills the place before", SPECS, "ring = set s.ring (slot s.tail) v; writer = filled v", "ring = set s.ring (slot (s.tail + 511)) v; writer = filled v"),
    ("in the model, the writer fills where the reader reads", SPECS, "ring = set s.ring (slot s.tail) v; writer = filled v", "ring = set s.ring (slot s.head) v; writer = filled v"),
    ("in the model, the tail goes on by two", SPECS, "tail = next s.tail; writer = resting", "tail = next (next s.tail); writer = resting"),
    ("in the model, the tail is stored and the put isn't counted", SPECS, "writer = resting; sent = s.sent ++ [ v ] }", "writer = resting }"),
    ("in the model, the writer stores the tail before it has written", SPECS, "writer_stores_to s (saw_head a b) = s", "writer_stores_to s (saw_head a b) = record s { tail = next s.tail; writer = resting; sent = s.sent ++ [ a ] }"),
    ("in the model, the reader reads when nothing waits", SPECS, "(record s { reader = waiting }) (record s { reader = holds (get_or s.ring (slot s.head) 0) })",
     "(record s { reader = holds (get_or s.ring (slot s.head) 0) }) (record s { reader = waiting })"),
    ("in the model, the reader reads at what it saw of the tail", SPECS, "reader = holds (get_or s.ring (slot s.head) 0) }", "reader = holds (get_or s.ring (slot seen) 0) }"),
    ("in the model, the head goes on by two", SPECS, "head = next s.head; reader = waiting", "head = next (next s.head); reader = waiting"),
    ("in the model, the reader stores the head before it has read", SPECS, "reader_stores_to s (saw_tail a) = s", "reader_stores_to s (saw_tail a) = record s { head = next s.head; reader = waiting; got = s.got ++ [ 0 ] }"),
    ("in the model, a take is counted twice", SPECS, "got = s.got ++ [ x ] }", "got = s.got ++ [ x, x ] }"),
    ("in the model, the queue starts with an entry", SPECS, "head = first; tail = first; writer", "head = first; tail = first + 1; writer"),
    ("in the model, the counters start at any number, also one that 32 bits can't hold", PROOFS,
     "length ring ≡ 512 → first < 4294967296 → Good (start ring first)", "length ring ≡ 512 → first < 4294967297 → Good (start ring first)"),
    ("the claim: at most 511 wait", PROOFS, "(run moves (start ring first)).tail ≤ 512)", "(run moves (start ring first)).tail ≤ 511)"),
    ("the claim: what was taken is what was put, with what waits after it", PROOFS,
     "    ((run moves (start ring first)).sent\n        ≡ (run moves (start ring first)).got\n", "    ((run moves (start ring first)).got\n        ≡ (run moves (start ring first)).sent\n"),
    ("the claim holds on a ring of any length", PROOFS, "(moves : List Move) → length ring ≡ 512 → first", "(moves : List Move) → length ring ≡ length ring → first"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "queue_broken"
    bad = 0
    try:
        for name, file, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "queue", copy)
            source = copy / file
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "--jobs=2", "//queue_broken:queue.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "queue passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
