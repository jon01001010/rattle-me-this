#!/usr/bin/env python3
"""Breaks the blocks on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../queue/faults.py.

    blocks/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`blocks.dev`). Prove the crate itself first, by `bazel build //blocks`. A fault is in the code unless it names
another file: one in `specs/Lib.antt` changes what is claimed, and the proofs as they stand have to stop fitting.
"""
import pathlib, shutil, subprocess, sys

CODE, SPECS = "src/lib.rt", "specs/Lib.antt"
FAULTS = [
    ("nothing changed", CODE, None, None),
    # Blocks in the text.
    ("the marker is any line with the name in it", CODE, '    if !same(&text[at..at + 8], b"// data ") {\n        return false;\n    }\n', ""),
    ("the marker's name isn't looked at", CODE, "    if !same(&text[at + 8..behind], name) {\n        return false;\n    }\n", ""),
    ("a marker may go on behind the name", CODE, "    trimmed(text, behind, end) == behind\n", "    true\n"),
    ("a name may run over the line's end", CODE, "    if end < behind {\n        return false;\n    }\n", "    if end < behind {\n        return true;\n    }\n"),
    ("the block begins with its marker", CODE, "            return Some(until(text, 10, at) + 1);", "            return Some(at);"),
    ("the search stops one line early", CODE, "    let last = text.len() - 8 - name.len();", "    let last = (text.len() - 8 - name.len()) / 2;"),
    ("the search goes on by one byte", CODE, "        at = until(text, 10, at) + 1;\n    }\n    None\n", "        at += 1;\n    }\n    None\n"),
    ("any comment is a line of the block", CODE, "    byte(text, at + 2) == 124\n", "    true\n"),
    ("the blank behind the bar is text", CODE, "if byte(text, at + 3) == 32 { at + 4 } else { at + 3 }", "at + 3"),
    ("every line ends with its newline", CODE, "if is_row(text, end + 1) { &text[start..end + 1] } else { &text[start..end] }", "if end < text.len() { &text[start..end + 1] } else { &text[start..end] }"),
    ("no line ends with its newline", CODE, "if is_row(text, end + 1) { &text[start..end + 1] } else { &text[start..end] }", "&text[start..end]"),
    ("the size counts the lines", CODE, "        n += row(text, at).len();", "        n += 1;"),
    ("a line that is left out counts double", CODE, "            skip -= piece.len();", "            skip = 0;"),
    ("the offset counts in every line", CODE, "            skip = 0;\n            if done", "            if done"),
    ("reading goes on when the room is full", CODE, "            if done >= out.len() {\n                return done;\n            }\n", ""),
    ("reading begins one byte late", CODE, "append(&piece[skip..], out, done)", "append(&piece[skip + 1..], out, done)"),
    ("each line goes over the one before", CODE, "done = append(&piece[skip..], out, done)", "done = append(&piece[skip..], out, 0)"),
    ("the bytes are written behind the end", CODE, "        if n + i >= to.len() {", "        if n + i > to.len() {"),
    # Blocks that were written.
    ("another module's block is taken for one's own", CODE, "    if b.owner != who {\n        return false;\n    }\n", ""),
    ("any block of the module is taken", CODE, "    same(front(&b.name, b.name_len), name)\n", "    true\n"),
    ("the text goes before what was written", CODE, "    if let Some(i) = mine(blocks, store.blocks, who, name) {\n        return Some(held(blocks, store, memory, who, name, i).len());\n    }\n", ""),
    ("the room is given for the length", CODE, "    &memory[at..at + blocks[i].len]\n", "    &memory[at..at + blocks[i].room]\n"),
    ("a written block is read from its start whatever the offset", CODE, "copy(behind(held(blocks, store, memory, who, name, i), offset), out)", "copy(held(blocks, store, memory, who, name, i), out)"),
    ("a block that got longer keeps its memory", CODE, "        if need <= blocks[i].room {", "        if need <= blocks[i].room + 1024 {"),
    ("a new block gets no memory of its own", CODE, "Some(Spot { entry: store.blocks, blocks: store.blocks + 1, at: store.used, room, used: store.used + room })", "Some(Spot { entry: store.blocks, blocks: store.blocks + 1, at: 0, room, used: store.used + room })"),
    ("the memory that was given out isn't counted", CODE, "Some(Spot { entry: store.blocks, blocks: store.blocks + 1, at: store.used, room, used: store.used + room })", "Some(Spot { entry: store.blocks, blocks: store.blocks + 1, at: store.used, room, used: store.used })"),
    ("a new block isn't counted", CODE, "entry: store.blocks, blocks: store.blocks + 1,", "entry: store.blocks, blocks: store.blocks,"),
    ("a new block goes over the first", CODE, "entry: store.blocks, blocks: store.blocks + 1,", "entry: 0, blocks: store.blocks + 1,"),
    ("a full table takes one more", CODE, "    if store.blocks >= blocks.len() {\n        return None;\n    }\n", ""),
    ("memory is given out that isn't there", CODE, "let new = need <= left && left - need >= (1024 - need % 1024) % 1024;", "let new = need <= left;"),
    ("there is never room", CODE, "let new = need <= left && left - need >= (1024 - need % 1024) % 1024;", "let new = need <= left && false;"),
    ("the entry's length is its room", CODE, "entry(who, name, s.at, from.len(), s.room)", "entry(who, name, s.at, s.room, s.room)"),
    ("the entry is the first module's", CODE, "entry(who, name, s.at, from.len(), s.room)", "entry(0, name, s.at, from.len(), s.room)"),
    ("the bytes go to the start of the memory", CODE, "    append(from, memory, s.at);\n", "    append(from, memory, 0);\n"),
    ("the bytes aren't written", CODE, "    append(from, memory, s.at);\n", ""),
    ("the memory in use isn't noted", CODE, "    store.used = s.used;\n", ""),
    ("a refused block is told as written", CODE, "        None => false,\n    }\n}\n\n/// An entry", "        None => true,\n    }\n}\n\n/// An entry"),
    ("a block that was new is counted although there was no memory", CODE, "        None => false,\n    }\n}\n\n/// An entry", "        None => { store.blocks += 0; store.used = memory.len(); false }\n    }\n}\n\n/// An entry"),
    ("a name may be longer than its room", CODE, "name.is_empty() || name.len() >= NAME", "name.is_empty()"),
    ("the size doesn't ask that the place is the block's", CODE, "    requires found { (start : ℕ) → place ≡ Some start → specs.Marked text.now name.now start × (start ≤ length text.now + 1) }\n    requires none { place ≡ None → specs.Unmarked text.now name.now }\n    ensures some {\n        (n : ℕ) → result ≡ Some n → (bytes : List ℕ) × specs.Holds text.now blocks.now store.now.blocks memory.now who name.now bytes\n            × (n ≡", "    ensures some {\n        (n : ℕ) → result ≡ Some n → (bytes : List ℕ) × specs.Holds text.now blocks.now store.now.blocks memory.now who name.now bytes\n            × (n ≡"),
    ("a part is read from the line behind the place", CODE, "Some(start) => Some(read_in(text, start, offset, out)),", "Some(start) => Some(read_in(text, until(text, 10, start), offset, out)),"),
    # A module that is gone.
    ("the blocks of a module that is gone stay", CODE, "            blocks[i].owner = NOBODY;\n", ""),
    ("everybody's blocks are forgotten", CODE, "        if blocks[i].owner == who {\n            blocks[i].owner = NOBODY;\n        }\n", "        blocks[i].owner = NOBODY;\n"),
    ("the blocks of the next module are forgotten too", CODE, "        if blocks[i].owner == who {\n", "        if blocks[i].owner == who || blocks[i].owner == who + 1 {\n"),
    ("the last block is always given up", CODE, "    while n > 0 && blocks[n - 1].owner == NOBODY {\n        n -= 1;\n    }\n", "    if n > 0 {\n        n -= 1;\n    }\n"),
    ("the last entry is taken for the count", CODE, "    while n > 0 && blocks[n - 1].owner == NOBODY {", "    while n > 0 && blocks[0].owner == NOBODY {"),
    ("all memory is given out again", CODE, "    store.used = reach(blocks, n, store.used);\n", "    store.used = 0;\n"),
    ("the memory reaches to where the last block begins", CODE, "        let end = blocks[i].at + blocks[i].room;", "        let end = blocks[i].at;"),
    ("only the bytes in use count, not their room", CODE, "        let end = blocks[i].at + blocks[i].room;", "        let end = blocks[i].at + blocks[i].len;"),
    # What is claimed.
    ("the claim: blocks share no memory, and none touches another", SPECS, "Apart at room c = (c.at + c.room ≤ at)", "Apart at room c = (c.at + c.room < at)"),
    ("the claim: writing changes nothing at all", SPECS, "(w ≢ who) ⊎ (k ≢ name) →\n    ((bytes", "(w ≢ who) ⊎ (w ≡ who) →\n    ((bytes"),
    ("the claim: the bar needs no blank", SPECS, "(at + 4) (at + 3)", "(at + 3) (at + 3)"),
    ("the claim: lines are joined without a newline", SPECS, "(is_row text (after text at)) (after text at) (line_end text at)", "(is_row text (after text at)) (line_end text at) (line_end text at)"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "blocks_broken"
    bad = 0
    try:
        for name, file, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "blocks", copy)
            source = copy / file
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "--jobs=2", "//blocks_broken:blocks.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "blocks passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
