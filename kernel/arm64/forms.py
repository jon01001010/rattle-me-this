#!/usr/bin/env python3
"""About the instructions that the compiler uses. Nothing here is part of the compiler.

    forms.py check FOLDER    every instruction of src/Checks.antt, as antt encodes it, against the GNU assembler; leaves FOLDER/checks.txt
    forms.py count OUT...    how often each form is in the code that compile.py wrote to these folders, by piece
"""
import collections
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True
import compile  # noqa: E402

RECORD = re.compile(r'record \{text = "([^"]*)"; word = (\d+)\}')
FORM = re.compile(r'record \{name = "([^"]*)"; mask = (\d+); bits = (\d+)\}')
CROSS = os.environ.get("CROSS", "aarch64-linux-gnu-")


def read_checks(folder):
    os.makedirs(folder, exist_ok=True)
    env = dict(os.environ)
    env.setdefault("ANTT_CACHE_DIR", os.path.abspath(folder) + "/cache")
    text = compile.run([compile.ANTT, "nf", "--whole", "--step-limit", "400000000000", "--memory-limit", "12GiB", "src/Checks.antt", "value"],
                       cwd=compile.COMPILER, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE).decode()
    pieces = []
    for part in text.split('record {piece = "')[1:]:
        forms = [(n, int(m), int(b)) for n, m, b in FORM.findall(part)]
        cases = [(t, int(w)) for t, w in RECORD.findall(part)]
        if len(cases) != part.count("text ="):
            compile.stop("a case can't be read")
        pieces.append((part[:part.index('"')], forms, cases))
    return pieces


def form_of(word, pieces):
    found = [(piece, name) for piece, forms, _ in pieces for name, mask, bits in forms if word & mask == bits]
    if len(found) != 1:
        compile.stop("0x%08x is of %s" % (word, "two forms: %s" % found if found else "no form"))
    return found[0]


def check(folder):
    pieces = read_checks(folder)
    # Two forms are apart if they differ in a bit that both fix.
    every = [(piece, *form) for piece, forms, _ in pieces for form in forms]
    for i, (p, name, mask, bits) in enumerate(every):
        for q, other, mask2, bits2 in every[:i]:
            if mask & mask2 & (bits ^ bits2) == 0:
                compile.stop("a word could be both %s of %s and %s of %s" % (name, p, other, q))
    wrong = 0
    for piece, forms, cases in pieces:
        base = os.path.join(folder, "checks." + piece)
        with open(base + ".S", "w") as out:
            out.write(".text\n" + "".join(text + "\n" for text, _ in cases))
        subprocess.run([CROSS + "gcc", "-mcpu=cortex-a53", "-c", base + ".S", "-o", base + ".o"], check=True)
        subprocess.run([CROSS + "objcopy", "-O", "binary", "-j", ".text", base + ".o", base + ".bin"], check=True)
        code = open(base + ".bin", "rb").read()
        if len(code) != 4 * len(cases):
            compile.stop("the assembler made %d bytes of %d instructions" % (len(code), len(cases)))
        seen = collections.Counter()
        for i, (text, word) in enumerate(cases):
            theirs = int.from_bytes(code[4 * i:4 * i + 4], "little")
            if word != theirs:
                wrong += 1
                if wrong <= 5:
                    print("%s: %s is 0x%08x here and 0x%08x in the assembler" % (piece, text, word, theirs))
            else:
                seen[form_of(word, pieces)] += 1
        missing = [name for name, _, _ in forms if not seen[piece, name]]
        if missing and not wrong:
            compile.stop("no case for: " + ", ".join(missing))
        print("%s: %d instructions of %d forms%s" % (piece, len(cases), len(forms), "" if wrong else ", the same as the assembler's"))
    if wrong:
        compile.stop("%d instructions are encoded wrongly" % wrong)


def count(outs):
    pieces = read_checks(os.path.join(outs[0], "forms"))
    seen = collections.Counter()
    for out in outs:
        image = os.path.join(out, "forms.bin")
        subprocess.run([CROSS + "gcc", "-c", out + "/image.S", "-o", image + ".o"], check=True)
        subprocess.run([CROSS + "objcopy", "-O", "binary", "-j", ".text.direct", image + ".o", image], check=True)
        code = open(image, "rb").read()
        for line in open(out + "/symbols"):
            offset, size, kind, _ = line.split(" ", 3)
            if kind == "code":
                for at in range(int(offset), int(offset) + int(size), 4):
                    seen[form_of(int.from_bytes(code[at:at + 4], "little"), pieces)] += 1
        os.remove(image)
        os.remove(image + ".o")
    total = sum(seen.values())
    for piece, forms, _ in pieces:
        used = [(seen[piece, name], name) for name, _, _ in forms]
        print("%s: %d instructions, %d of %d forms" % (piece, sum(n for n, _ in used), sum(1 for n, _ in used if n), len(forms)))
        for n, name in sorted(used, key=lambda it: -it[0]):
            print("  %8d  %5.2f%%  %s" % (n, 100 * n / total, name))
    print("in all: %d instructions of %d forms" % (total, sum(1 for n in seen.values() if n)))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "check":
        check(sys.argv[2])
    elif len(sys.argv) >= 3 and sys.argv[1] == "count":
        count(sys.argv[2:])
    else:
        sys.exit(__doc__)
