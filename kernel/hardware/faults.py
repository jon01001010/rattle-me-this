#!/usr/bin/env python3
"""Breaks the hardware check on purpose, in a copy, and checks that the prover refuses each broken one.

    python3 hardware/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

`FAULTS` has the format of `break.py`'s lists, so it can be moved there as it is. Prove the crate itself first, by `bazel build //hardware`.
Two of the faults are what NEos's own check leaves to the driver: the length of a transfer, and which registers hold addresses.
"""
import pathlib, shutil, subprocess, sys

FAULTS = [
    ("nothing changed", None, None),
    # What NEos leaves to the driver.
    ("NEos: only the start of a transfer is checked, not its length", " || after.len > room - after.place", ""),
    ("NEos: the driver's footer alone says which registers hold addresses", "if is_held(pairs, reg) || is_named(regs, reg) {", "if is_named(regs, reg) {"),
    # Registers.
    ("a write to a register that wasn't given", "    if !is_given(mmio, reg) {\n        return Wrote::No(Refusal::NotGiven);\n    }\n", ""),
    ("a wait for a register that wasn't given", "    if !is_given(mmio, reg) {\n        return None;\n    }\n", ""),
    ("half a register", "reg % 4 != 0 || ", ""),
    ("memory below the peripherals", "reg < FIRST || ", ""),
    ("past the peripherals", " || reg >= END", ""),
    ("a register that begins before its range", "reg >= range.start && ", ""),
    ("a register that ends after its range", "reg <= range.end - 4", "reg <= range.end - 1"),
    ("the footer's last range isn't looked at", "while i < mmio.len() {", "while i + 1 < mmio.len() {"),
    ("a wait of any length", "Some(WAIT)", "Some(us)"),
    # The firmware.
    ("33 numbers for the firmware", "WORDS: u32 = 32", "WORDS: u32 = 33"),
    ("a request with no numbers", "words < 1 || ", ""),
    ("any tag will do", "if tags[i] == tag {", "if tags[i] == tags[i] {"),
    # The area.
    ("an area larger than the footer says", " && want <= m", ""),
    ("an area of more than 1 MB", " && want <= MOST", ""),
    ("a copy that runs past the area", "n != 0 && at < room && n <= room - at", "n != 0 && at < room"),
    ("a copy of one byte too many", "n <= room - at", "n <= room - at + 1"),
    # Where a controller is pointed.
    ("a place one past the area", "value >= area.len", "value > area.len"),
    ("the module's number goes into the register as it is", "out = area.base + value;", "out = value;"),
    ("the address goes round past 4 GB", " || value > 4294967295 - area.base", ""),
    ("the kernel's last pair isn't looked at", "while i < pairs.len() {\n        if pairs[i].addr == reg {", "while i + 1 < pairs.len() {\n        if pairs[i].addr == reg {"),
    ("dma_regs with a step of 0", "group.step != 0 && ", ""),
    ("dma_regs names more registers than its count", " && off / group.step < group.count", ""),
    # The whole transfer.
    ("a new length isn't checked against the place", "        if pair.addr == reg || pair.len == reg {\n            if i >= spans.len() {\n                return false;", "        if pair.addr == reg {\n            if i >= spans.len() {\n                return false;"),
    ("a new length is checked as if it were 0", "let after = next(pair, spans[i], reg, place, value);", "let after = next(pair, spans[i], reg, place, 0);"),
    ("the last pair's transfer isn't checked", "    while i < pairs.len() {\n        let pair = pairs[i];\n        if pair.addr == reg || pair.len == reg {\n            if i >= spans.len() {", "    while i + 1 < pairs.len() {\n        let pair = pairs[i];\n        if pair.addr == reg || pair.len == reg {\n            if i >= spans.len() {"),
    ("another module's pair is written", "after.owner != me || ", ""),
    ("a transfer that starts past the area", " || after.place > room", ""),
    ("the length is taken from all bits of the register", "after.len = value & pair.mask;", "after.len = value;"),
    ("the write isn't noted", "    note(pairs, spans, reg, value, out);\n", ""),
    ("the address is noted where the place belongs", "note(pairs, spans, reg, value, out);", "note(pairs, spans, reg, out, out);"),
    ("the write is noted for no pair", "note(pairs, spans, reg, value, out);", "note(&pairs[0..0], spans, reg, value, out);"),
    ("a new length isn't noted", "        if pair.addr == reg || pair.len == reg {\n            spans[i] = next", "        if pair.addr == reg {\n            spans[i] = next"),
    ("a refused write is noted", "if !fits(pairs, spans, me, area.len, reg, value, out) {\n", "if !fits(pairs, spans, me, area.len, reg, value, out) {\n        note(pairs, spans, reg, value, out);\n"),
    ("a pair with nothing noted for it is let through", "            if i >= spans.len() {\n                return false;\n            }\n            let after", "            let after"),
    # Taking and giving back.
    ("another module's pair is taken", "            if owner != me && owner != NOBODY {\n                return false;\n            }\n", ""),
    ("a pair is taken with a length already in it", "Span { owner: me, place: 0, len: 0 }", "Span { owner: me, place: 0, len: 4096 }"),
    ("a list with a register twice is taken from", "if me == NOBODY || !is_plain(pairs) {", "if me == NOBODY {"),
    ("an address register that is also a length register passes as plain", "            if one.addr == other.len {\n                return false;\n            }\n", ""),
    ("two pairs with one length register pass as plain", "one.addr == other.addr || one.len == other.len", "one.addr == other.addr"),
    ("the reset points the controller at address 0", "Order { addr: pair.addr, value: area.base }", "Order { addr: pair.addr, value: 0 }"),
    ("the reset leaves a length", "Order { addr: pair.len, value: 0 }", "Order { addr: pair.len, value: 4096 }"),
    ("giving back takes the others' pairs", "if spans[i].owner == me {", "if spans[i].owner != me {"),
    ("giving back leaves the last pair", "while i < spans.len() {\n        if spans[i].owner == me {", "while i + 1 < spans.len() {\n        if spans[i].owner == me {"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "hardware_broken"
    bad = 0
    try:
        for name, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "hardware", copy)
            source = copy / "src/lib.rt"
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "//hardware_broken:hardware.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "hardware passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
