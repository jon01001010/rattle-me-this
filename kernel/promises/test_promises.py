#!/usr/bin/env python3
"""Tests for promises.py: test_promises.py [NBCALL]

With NBCALL, the pipeline's nbcall.c built with NEos's interpreter, it also runs NB there and compares the
answers, since a proof is only as good as the description of what NB does.
"""
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import z3

import promises as p

here = Path(__file__).parent
files = [(here / f).read_text() for f in ("compare64.nb", "loops.nb")]
failed = 0
LOW, HIGH = -2**31, 2**31 - 1
EDGE = [0, 1, -1, 2, 3, 31, 32, 33, HIGH, LOW, LOW + 1]
random.seed(1)


def check(name, good):
    global failed
    failed += not good
    print("ok  " if good else "FAIL", name)


def verdict(text):
    return [v for _, v, _ in p.verdicts(text)]


def one(lines, code="get a", start="param a"):
    return verdict("func f -> i32\n" + "".join(f"  // {l}\n" for l in lines) + f"  {start}\n  {code}\nend\n")[0]


for text in files:
    numbers, words = p.convert(text, True), p.convert(text, False)
    check("words to numbers and back is the same, and changes only promises",
          p.convert(numbers, False) == words and p.convert(numbers, True) == numbers and p.convert(words, True) == numbers
          and all(a == b or p.PROMISE.match(a) for a, b in zip(text.split("\n"), numbers.split("\n"))))
    check("every function is proved, from words and from numbers", set(verdict(text)) == set(verdict(numbers)) == {"PROVED"})

# ---- mistakes in the code ----
SWAP = {"and": "or", "or": "and", "eq": "ne", "lt": "le", "lt_u": "lt", "gt": "lt", "gt_u": "gt", "eqz": "push 0 ne",
        "shr": "shr_u", "div": "div_u", "add": "sub", "sub": "add", "push 1": "push 2", "push 0": "push 1", "get alo": "get ahi",
        "get blo": "get bhi", "get a": "get n", "get n": "get a", "get r": "get i", "get i": "get r", "get x": "get y",
        "branch 1": "branch 0", "jump 0": "jump 1", "return": "nop"}
caught, missed = 0, []
for text in files:
    for f in p.FUNCTION.finditer(text):
        names = p.names_of(f[2])[1]
        for old, new in SWAP.items():
            if new.startswith("get") and new[4:] not in names:
                continue
            for at in re.finditer(rf"(?<![\w.]){old}(?!\w)", f[2]):
                if "//" in f[2][f[2].rfind("\n", 0, at.start()) + 1:at.start()]:
                    continue
                found = verdict(f"func f{f[2][:at.start()]}{new}{f[2][at.end():]}end\n")[0]
                caught += found in ("BROKEN", "NOT PROVED")
                if found not in ("BROKEN", "NOT PROVED"):
                    missed.append(f"{f[1]}: {old} to {new}: {found}")
check(f"{caught} mistakes in the code were caught, and {len(missed)} weren't {missed}", caught > 60 and not missed)

# ---- promises that are missing, wrong or empty ----
without = []
for f in p.FUNCTION.finditer(files[1]):
    for line in p.PROMISE.finditer(f[2]):
        if line[2] != "ensures":
            found = verdict(f"func f{f[2].replace(line[0], '', 1)}end\n")[0]
            without.append(found == ("IF IT ENDS" if line[2] == "shrinks" else "BROKEN" if line[2] == "requires" else "NOT PROVED"))
check(f"each of {len(without)} hints and conditions is needed", len(without) == 10 and all(without))
check("a loop that never ends isn't proved",
      one(["ensures 20 32 -2 0"], "loop jump 0 end get a") == "IF IT ENDS"
      and verdict("func f -> i32\n  // ensures 20 32 -2 0\n  param a\n  loop\n    // shrinks 3 0\n    jump 0\n  end\n  get a\nend\n") == ["NOT PROVED"])
check("a promise that no answer breaks says nothing", one(["ensures ge_u 32 answer number 0"]) == one(["ensures push 1"]) == "SAYS NOTHING")
check("requires that can't be true proves nothing", one(["requires ne 32 a a", "ensures add 32 a a"]) == "NEVER TRUE")
check("a wrong promise is broken", one(["ensures add 32 a number 1"]) == "BROKEN")
check("ensures means what was passed, and not a later value",
      one(["ensures 20 32 -2 0"], "get a push 1 add tee a") == "BROKEN" and one(["ensures 10 32 0 -1 1"], "get a push 1 add tee a") == "PROVED")
check("code that could stop the module isn't proved",
      one(["ensures div_u 32 a b"], "get a get b div_u", "param a param b") == one(["ensures 20 32 -2 0"], "push 1 get a mod drop get a") == "BROKEN")
bad = ["ensures", "ensures 99 32 0", "ensures 20 16 0 0", "ensures 20 32 0", "ensures 20 32 0 0 0 0", "ensures 20 64 0 0", "ensures 20 32 0 7",
       "ensures 20 32 0 -9", "ensures 20 32 0 -1", "ensures 10 64 -1 1 -1 2", "ensures 20 64 -2 0", "ensures 20 32 0 -1 4294967296",
       "ensures lss 32 a a", "ensures get b", "ensures 3", "ensures 3 0 3 0", "ensures 20", "ensures 40 3 0", "ensures 3 0 40",
       "ensures 10 32 -2 0", "requires 20 32 -2 0", "requires 10 32 0 0", "keeps 20 32 0 0", "shrinks 3 0"]
wrong = [b for b in bad if one([b, "ensures 20 32 -2 0"]) != "REFUSED"]
check(f"{len(bad)} improper promises are refused {wrong}", not wrong)
stray = ["func f -> i32\n  param a\n  get a // ensures 20 32 -2 0\nend\n", "func f -> i32\n  //ensures 20 32 -2 0\n  param a\n  get a\nend\n",
         "// ensures 20 32 -2 0\nfunc f -> i32\n  param a\n  get a\nend\n", "func f -> i32\n  // Ensures: eq 32 answer a\n  param a\n  get a\nend\n",
         "func f -> i32\n  param a\n  get a\n  // ensures 20 32 -2 0\nend\n"]
check("a promise in the wrong place is refused, and not passed over", [verdict(s) for s in stray] == [["REFUSED"]] * 5)
check("code that it doesn't know isn't tried",
      [one(["ensures 20 32 -2 0"], c) for c in ("get a load", "call g", "global_get g", "get a fneg", "drop", "loop drop push 1 jump 0 end", "loop push 1 jump 0 end get a",
                                             "jump 3", "get b", "nop")] == ["NOT TRIED"] * 10)

# ---- what the questions mean, against Python's whole numbers ----
def reference(word, a, b, size):
    sign = lambda v: (v + (1 << (size - 1))) % (1 << size) - (1 << (size - 1))
    a, b, ua, ub = sign(a), sign(b), a % (1 << size), b % (1 << size)
    cut = lambda x, y: abs(x) // abs(y) * (1 if (x < 0) == (y < 0) else -1)
    if word in ("div", "mod", "div_u", "mod_u") and b == 0 or word == "div" and (a, b) == (-(1 << (size - 1)), -1):
        return None
    shift = ub % size
    return {"eq": lambda: a == b, "ne": lambda: a != b, "lt": lambda: a < b, "gt": lambda: a > b, "le": lambda: a <= b, "ge": lambda: a >= b,
            "eqz": lambda: a == 0, "lt_u": lambda: ua < ub, "gt_u": lambda: ua > ub, "le_u": lambda: ua <= ub, "ge_u": lambda: ua >= ub,
            "add": lambda: a + b, "sub": lambda: a - b, "mul": lambda: a * b, "div": lambda: cut(a, b), "mod": lambda: a - b * cut(a, b),
            "div_u": lambda: ua // ub, "mod_u": lambda: ua % ub, "and": lambda: ua & ub, "or": lambda: ua | ub, "xor": lambda: ua ^ ub,
            "shl": lambda: ua << shift, "shr": lambda: a >> shift, "shr_u": lambda: ua >> shift}[word]() % (1 << size)


wrong, count = set(), 0
for size in (32, 64):
    edge = EDGE + [2**(size - 1) - 1, -2**(size - 1), 2**32, 2**32 - 1]
    pairs = [(a, b) for a in edge for b in edge] + [(random.getrandbits(size), random.getrandbits(size)) for _ in range(40)]
    for word in p.QUESTION:
        for a, b in pairs:
            x, y = z3.BitVecVal(a, size), z3.BitVecVal(b, size)
            fine = z3.is_true(z3.simplify(p.allowed(word, x, y)))
            ours = z3.simplify(p.apply(word, x, y)).as_long() if fine else None
            count += 1
            if ours != reference(word, a, b, size):
                wrong.add((word, size))
check(f"{count} answers to the questions are right, by Python's own whole numbers {wrong or ''}", not wrong)

# ---- against NEos's interpreter ----
if len(sys.argv) > 1:
    def kernel(module, calls):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "m.nb").write_text(module)
            out = subprocess.run([sys.argv[1], Path(d) / "m.nb"], input="".join(" ".join(map(str, c)) + "\n" for c in calls), capture_output=True, text=True)
        lines = [l for l in out.stdout.split("\n") if l]
        assert len(lines) == len(calls), (len(lines), len(calls), out.stdout[:300], out.stderr[:300])
        return [int(m[1]) if (m := re.search(r"= (-?\d+)$", l)) else None for l in lines]

    def ours(code, names, args):
        """What the tool thinks the code gives for these numbers, or None if the module stops."""
        _, steps = p.read_code(" -> i32\n" + code, names[:len(args)], names)
        walk = p.Walk(names, None)
        zero = [z3.BitVecVal(0, 32)] * (len(names) - len(args))
        ways = walk.run(steps, p.State([], [z3.BitVecVal(a, 32) for a in args] + zero, []))
        true = lambda c: z3.is_true(z3.simplify(z3.And(c)))
        if any(true(s.known) and not true([goal]) for _, s, goal in walk.goals):
            return None
        way, = [s for _, s in ways if true(s.known)]
        return z3.simplify(way.stack[-1]).as_signed_long()

    def program(depth, levels, room):
        """Random NB that leaves the stack as it was, with blocks, ifs, jumps and returns."""
        out = []
        value = lambda: random.choice([f"get {random.choice('abxy')}", f"push {random.choice(EDGE)}"])
        maths = [w for w in p.QUESTION if w != "eqz"]
        for _ in range(random.randint(1, 4)):
            pick = random.random()
            sum_ = f"{value()} {value()} {random.choice(maths)}"
            if pick < .5 or depth == 0:
                out.append(random.choice([f"{sum_} set {random.choice('abxy')}", f"{sum_} tee x drop",
                                          f"{value()} {value()} {sum_} select set y", f"{value()} eqz set x"]))
            elif pick < .7:
                out.append(f"{sum_} if {program(depth - 1, levels + 1, room)} else {program(depth - 1, levels + 1, room)} end")
            elif pick < .85:
                out.append(f"block {program(depth - 1, levels + 1, room)} end")
            elif levels:
                out.append(f"{sum_} branch {random.randrange(levels)}")
            else:
                out.append(f"{sum_} if {value()} return end")
        return "\n  ".join(out)

    words = [w for w in p.NUMBER if w not in ("push", "get")]
    codes = {f"w{i}": {"eqz": "get a eqz", "select": "get a get b push 1 select"}.get(w, f"get a get b {w}") for i, w in enumerate(words)}
    calls = [(n, a, b) for n in codes for a in EDGE for b in EDGE]
    codes |= {f"r{i}": program(3, 0, 0) + "\n  get x get y xor get a add" for i in range(150)}
    calls += [(f"r{i}", random.choice(EDGE), random.choice(EDGE + [random.randint(LOW, HIGH)])) for i in range(150) for _ in range(6)]
    head = "  param a\n  param b\n  local x\n  local y\n  "
    theirs = kernel("\n".join(f"export func {n} -> i32\n{head}{c}\nend\n" for n, c in codes.items()), calls)
    mine = [ours(head + codes[n], ["a", "b", "x", "y"], (a, b)) for n, a, b in calls]
    wrong = {c[0] for c, t, m in zip(calls, theirs, mine) if t != m}
    check(f"{len(calls)} runs of {len(codes)} functions end as they do in NEos, {theirs.count(None)} by stopping the module {sorted(wrong)[:5] or ''}",
          not wrong and theirs.count(None) > 20)

    small = [(a, n) for a in EDGE + [12345] for n in range(0, 12)]
    grid = [(w, h) for w in range(8) for h in range(8)]
    wrap = lambda v: (v + 2**31) % 2**32 - 2**31
    cases = [(f, a, n, wrap(a * n)) for f in ("pr_times", "pr_countdown") for a, n in small] + [("pr_grid", w, h, w * h) for w, h in grid]
    cases += [("pr_max", a, b, max(a, b)) for a in EDGE for b in EDGE]
    check(f"{len(cases)} answers of the proved loops are right in NEos",
          kernel(p.convert(files[1], True), [c[:3] for c in cases]) == [c[3] for c in cases])
sys.exit(1 if failed else 0)
