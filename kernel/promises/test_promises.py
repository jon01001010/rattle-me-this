#!/usr/bin/env python3
"""Tests for promises.py: test_promises.py [NBCALL]

With NBCALL, the pipeline's nbcall.c built with NEos's interpreter, it also runs every word there and
compares the answers, since a proof is only as good as the description of the words.
"""
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import promises as p

text = (Path(__file__).parent / "compare64.nb").read_text()
numbers = p.convert(text, True)
failed = 0


def check(name, good):
    global failed
    failed += not good
    print("ok  " if good else "FAIL", name)


tidy = p.convert(text, False)
check("words, numbers and words again give the same", p.convert(numbers, False) == tidy)
check("converting twice changes nothing", p.convert(numbers, True) == numbers and p.convert(tidy, False) == tidy)
check("only promise lines change", all(a == b or "// ensures" in a for a, b in zip(text.split("\n"), numbers.split("\n"))))
check("all six are proved, from words and from numbers",
      [v for _, v, _ in p.verdicts(text)] == [v for _, v, _ in p.verdicts(numbers)] == ["PROVED"] * 6)

# Change one word of the code at a time. Each has to be caught, unless the change makes no difference.
SWAP = {"and": "or", "or": "and", "eq": "ne", "lt": "le", "lt_u": "lt", "ge_u": "gt_u", "gt": "ge", "gt_u": "gt",
        "eqz": "push 0 ne", "shr": "shr_u", "get alo": "get ahi", "get blo": "get bhi"}
caught, missed = 0, []
for f in p.FUNCTION.finditer(numbers):
    for old, new in SWAP.items():
        for at in re.finditer(rf"(?<![\w.]){old}(?!\w)", f[2]):
            if "//" in f[2][f[2].rfind("\n", 0, at.start()) + 1:at.start()]:
                continue
            body = f[2][:at.start()] + new + f[2][at.end():]
            promise = p.PROMISE.search(body)[2]
            verdict, detail = p.prove(f[1], body, promise)
            if verdict == "BROKEN":
                caught += 1
            else:
                missed.append(f"{f[1]}: {old} -> {new}: {verdict}")
check(f"{caught} changes to the code were caught; not caught: {missed}", caught >= 20 and not missed)


def one(promise, code="get a"):
    return next(p.verdicts(f"func f -> i32\n  // ensures {promise}\n  param a\n  {code}\nend\n"))[1]


check("a promise that is always true says nothing", one("push 1") == one("get result get result eq") == "SAYS NOTHING")
check("a wrong promise is broken", one("get result push 0 eq") == "BROKEN")
check("unknown words, numbers and names are refused",
      [one(x) for x in ("store", "99", "3 7", "get b", "3", "get a get a", "eq")] == ["REFUSED"] * 7)
check("code with loops, memory or calls isn't tried", one("get result get a eq", "get a load") == "NOT TRIED")

if len(sys.argv) > 1:
    import z3
    random.seed(1)
    edge = [0, 1, -1, 2, 31, 32, 33, 2**31 - 1, -2**31, -2**31 + 1]
    words = [w for w in p.NUMBER if w not in ("push", "get")]
    module = "\n".join(f"export func w_{w} -> i32\n  param a\n  param b\n  param c\n  "
                       + {"eqz": "get a eqz", "select": "get a get b get c select"}.get(w, f"get a get b {w}")
                       + "\nend\n" for w in words)
    calls = [(w, a, b, random.choice([0, 1, -1, 2])) for w in words for a in edge for b in edge]
    calls += [(w, *(random.randrange(-2**31, 2**31) for _ in range(3))) for w in words for _ in range(50)]
    with tempfile.TemporaryDirectory() as d:
        file = Path(d) / "w.nb"
        file.write_text(module)
        out = subprocess.run([sys.argv[1], file], input="".join(f"w_{w} {a} {b} {c}\n" for w, a, b, c in calls),
                             capture_output=True, text=True).stdout.split("\n")
    kernel = [int(line.rsplit("= ", 1)[1]) for line in out if "= " in line]
    slots = ["a", "b", "c"]
    code = {f[1][2:]: list(p.steps(p.to_numbers(re.sub(r"-> i32|param \w+", "", f[2]), slots))) for f in p.FUNCTION.finditer(module)}
    ours = [z3.simplify(p.run(code[w], [z3.BitVecVal(v, 32) for v in abc])).as_signed_long() for w, *abc in calls]
    wrong = {w[0] for w, k, o in zip(calls, kernel, ours) if k != o}
    check(f"{len(calls)} answers for {len(words)} words are the same as NEos's interpreter gives {wrong or ''}",
          len(kernel) == len(calls) and kernel == ours)
sys.exit(1 if failed else 0)
