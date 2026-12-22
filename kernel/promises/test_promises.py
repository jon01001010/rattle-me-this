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
files = [(here / f).read_text() for f in ("compare64.nb", "loops.nb", "memory.nb")]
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


def of(text, name):
    return next(p.verdicts(text, name))[1]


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
        "branch 1": "branch 0", "jump 0": "jump 1", "return": "nop", "store8": "store", "load8": "load", "store": "store8", "load": "load8",
        "get to": "get from", "get from": "get to", "get p": "get q", "get q": "get p", "get where": "get base", "get base": "get where",
        "get size": "get v", "get v": "push 7", "call pm_fill": "drop drop drop", "call double": "nop", "global_set budget": "drop",
        "push 2": "push 3", "get x": "push 1", "ge_u": "gt_u", "global_get budget": "push 5"}
# pm_guest_put promises where it writes, and not what. So a wrong value keeps its promise.
LEFT_OUT = ["pm_guest_put: get v to push 7: PROVED"]
caught, missed = 0, []
for text in files:
    for f in p.FUNCTION.finditer(text):
        names = p.names_of(f[2])[1]
        for old, new in SWAP.items():
            if new.startswith("get") and new[4:] not in names:
                continue
            if "ensures" not in f[2]:
                continue
            for at in re.finditer(rf"(?<![\w.]){old}(?!\w)", f[2]):
                if "//" in f[2][f[2].rfind("\n", 0, at.start()) + 1:at.start()]:
                    continue
                at0 = f.start(2)
                found = of(text[:at0 + at.start()] + new + text[at0 + at.end():], f[1])
                caught += found in ("BROKEN", "NOT PROVED", "NOT TRIED")
                if found not in ("BROKEN", "NOT PROVED", "NOT TRIED"):
                    missed.append(f"{f[1]}: {old} to {new}: {found}")
check(f"{caught} mistakes in the code were caught, and only what no promise speaks of wasn't {missed}", caught > 120 and missed == LEFT_OUT)

# ---- promises that are missing, wrong or empty ----
without = {}
for text in files[1:]:
    for f in p.FUNCTION.finditer(text):
        for line in p.PROMISE.finditer(f[2]):
            if line[2] != "ensures":
                at0 = f.start(2)
                found = of(text[:at0 + line.start()] + text[at0 + line.end():], f[1])
                if found not in ("BROKEN", "NOT PROVED", "IF IT ENDS") or (found == "IF IT ENDS") != (line[2] == "shrinks"):
                    without[f[1], line[3]] = found
check(f"without any one of the hints and conditions, the proof fails {without or ''}", not without)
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
       "ensures 10 32 -2 0", "requires 20 32 -2 0", "requires 10 32 0 0", "keeps 20 32 0 0", "shrinks 3 0 3 0",
       "ensures 100 8 0", "ensures 100 32 0 0", "ensures 101 8 0 0", "ensures 103 8 -5 0 0", "requires 100 8 0 0", "requires 102 8 0 0 0", "shrinks 103 8 0 0",
       "ensures 20 32 -4 0", "ensures 20 32 -3 -2 0", "ensures 20 32 -3 -3 0 0", "ensures 20 32 -5", "ensures 20 32 -5 7"]
wrong = [b for b in bad if one([b, "ensures 20 32 -2 0"]) != "REFUSED"]
check(f"{len(bad)} improper promises are refused {wrong}", not wrong)
stray = ["func f -> i32\n  param a\n  get a // ensures 20 32 -2 0\nend\n", "func f -> i32\n  //ensures 20 32 -2 0\n  param a\n  get a\nend\n",
         "// ensures 20 32 -2 0\nfunc f -> i32\n  param a\n  get a\nend\n", "func f -> i32\n  // Ensures: eq 32 answer a\n  param a\n  get a\nend\n",
         "func f -> i32\n  param a\n  get a\n  // ensures 20 32 -2 0\nend\n"]
check("a promise in the wrong place is refused, and not passed over", [verdict(s) for s in stray] == [["REFUSED"]] * 5)
check("code that it doesn't know isn't tried",
      [one(["ensures 20 32 -2 0"], c) for c in ("get a mem_grow", "call g", "global_get g", "get a fneg", "drop", "loop drop push 1 jump 0 end", "loop push 1 jump 0 end get a",
                                             "jump 3", "get b", "nop")] == ["NOT TRIED"] * 10)

# ---- calls ----
CALLER = "func f -> i32\n  // ensures add 32 a number 1\n  param a\n  get a call g\nend\n"
G = "func g -> i32\n  {}\n  param x\n  {}\nend\n"
check("a call relies on what is ensured, and not on the code",
      of(CALLER + G.format("// ensures add 32 x number 1", "get x push 1 add"), "f") == "PROVED"
      and of(CALLER + G.format("// ensures ne 32 answer x", "get x push 1 add"), "f") == "NOT PROVED"
      and of(CALLER + G.format("", "get x push 1 add"), "f") == "PROVED" and of(CALLER + G.format("", "get x push 2 add"), "f") == "BROKEN")
check("a proof that relies on something unproved says so, all the way down",
      of(CALLER + G.format("// ensures add 32 x number 1", "get x push 2 add"), "f") == "RESTS ON"
      and of("func e -> i32\n  // ensures add 32 a number 1\n  param a\n  get a call f\nend\n" + CALLER
             + G.format("// ensures add 32 x number 1", "get x push 2 add"), "e") == "RESTS ON"
      and of(CALLER + G.format("// ensures add 32 x number 1", "get x fneg"), "f") == "NOT TRIED")
check("a caller has to keep a requires",
      of(CALLER + G.format("// requires ne 32 x number 0\n  // ensures add 32 x number 1", "get x push 1 add"), "f") == "BROKEN"
      and of(CALLER + G.format("// requires ne 32 x number 0", "get x push 1 add"), "f") == "BROKEN")
check("a function can't prove itself by calling itself",
      of("func f -> i32\n  // ensures 20 32 -2 -1 7\n  param a\n  get a call f\nend\n", "f") == "IF IT ENDS"
      and of("func f -> i32\n  // ensures 20 32 -2 -1 7\n  // shrinks 3 0\n  param a\n  get a call f\nend\n", "f") == "BROKEN"
      and of("func f -> i32\n  param a\n  get a call f\nend\nfunc g -> i32\n  // ensures 20 32 -2 0\n  param a\n  get a call f\nend\n", "g") == "NOT TRIED")
TWO = "func f -> i32\n  // ensures 20 32 -2 -1 7\n  // shrinks {}\n  param a\n  get a call g\nend\nfunc g -> i32\n  // ensures 20 32 -2 -1 7\n  // shrinks 3 0\n  param a\n  get a {} call f\nend\n"
check("nor can two that call each other", of(TWO.format("3 0", ""), "f") != "PROVED" and of(TWO.format("3 0", "push 1 sub"), "f") != "PROVED")
GLOBAL = "global n 0\nfunc f -> i32\n  // ensures 20 32 -2 -3 -4 0\n  global_get n  call g  global_get n  drop\nend\nfunc g\n  // ensures 100 8\n  {}\nend\n"
check("a call can change the globals that it reaches", of("global n 0\nfunc f -> i32\n  // ensures 20 32 -2 -3 -4 0\n  call g  global_get n\nend\nfunc g\n  // ensures 100 8\n  {}\nend\n".format("push 1 global_set n"), "f") == "NOT PROVED"
      and of(GLOBAL.format("push 1 global_set n"), "f") == "PROVED")
LOOP = "global n 0\nfunc f -> i32\n  // ensures 20 32 -2 {}\n  param a\n  push 5 global_set n\n  block loop\n    // shrinks 3 0\n    get a eqz branch 1\n    {} global_set n\n    get a push 1 sub set a  jump 0\n  end end\n  global_get n\nend\n"
check("a loop can change the globals that it sets", of(LOOP.format("-1 5", "push 6"), "f") == "NOT PROVED" and of(LOOP.format("-1 5", "push 6 drop push 5"), "f") == "NOT PROVED")
MEM = "func f -> i32\n  // requires inside 8 p number 4\n  // ensures 20 32 -2 -1 5\n  param p\n  get p push 5 store  get p call g  get p load\nend\nfunc g\n  // requires inside 8 p number 4\n  // ensures {}\n  param p\n  get p push {} store\nend\n"
check("a call can change the memory", of(MEM.format("only 8 p number 4", 6), "f") == "NOT PROVED" and of(MEM.format("eq 32 at p number 5", 5), "f") == "PROVED")
for claim in ("ensures only 8 p n", "ensures filled 8 p n v"):
    check(f"pm_two needs '{claim}' of pm_fill", of(files[2].replace("  // " + claim + "\n", "", 1), "pm_two") == "NOT PROVED")
check("a store or load that could leave the memory isn't proved",
      [one([r, "ensures push 1 push 1 eq get at a drop"][:0] + ([r] if r else []) + ["ensures 20 32 -2 0"], c) for r, c in
       (("", "get a load drop get a"), ("requires inside 8 a number 3", "get a load drop get a"), ("requires inside 8 a number 4", "get a load drop get a"),
        ("requires inside 8 a number 4", "get a load 1 drop get a"), ("", "push 65532 load drop get a"), ("", "push 65533 load drop get a"))]
      == ["BROKEN", "BROKEN", "PROVED", "BROKEN", "PROVED", "BROKEN"])
check("rem_u is mod_u", one(["requires ne 32 a number 0", "ensures mod_u 32 number 7 a"], "push 7 get a rem_u") == "PROVED")
check("a store changes only its own bytes",
      [one(["requires inside 8 a number 8", f"ensures only 8 a number {n}"], "get a push 9 store get a") for n in (4, 3, 0)] == ["PROVED", "BROKEN", "BROKEN"])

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

# Stretches of memory, against going through every address.
SPACE = 40
wrong, truths = [], []
for _ in range(400):
    old = [random.randrange(3) for _ in range(SPACE)]
    word = random.choice(list(p.REGION))
    v = [random.randrange(0, 14) for _ in range({"only": random.choice([0, 2, 4])}.get(word, p.REGION_NEEDS.get(word)))]
    v = [x + 12 * (i % 4 == 2) if word in ("apart", "only") else x for i, x in enumerate(v)]
    new = old[:]
    if word == "filled":
        v[2] %= 3
        new[v[0]:v[0] + v[1]] = [v[2]] * v[1]
    elif word == "copied":
        new[v[0]:v[0] + v[1]] = old[v[2]:v[2] + v[1]]
    if random.random() < .6:
        new[random.randrange(30)] = random.randrange(3)
    size = random.choice([SPACE, SPACE, 14]) if word == "inside" else SPACE
    at = range(SPACE)
    truth = {"only": lambda: all(new[x] == old[x] or any(a <= x < a + n for a, n in zip(v[::2], v[1::2])) for x in at),
             "filled": lambda: all(new[x] == v[2] for x in range(v[0], v[0] + v[1])),
             "copied": lambda: all(new[v[0] + k] == old[v[2] + k] for k in range(v[1])),
             "inside": lambda: v[1] == 0 or v[0] + v[1] <= size,
             "apart": lambda: not set(range(v[0], v[0] + v[1])) & set(range(v[2], v[2] + v[3]))}[word]()

    def memory(content):
        array = z3.K(z3.BitVecSort(32), z3.BitVecVal(0, 8))
        for k, byte in enumerate(content):
            array = z3.Store(array, z3.BitVecVal(k, 32), z3.BitVecVal(byte, 8))
        return p.remember(lambda x: z3.Select(array, x))
    zero = [z3.BitVecVal(x, 32) for x in v]
    entry, now = (p.View(zero, [], memory(m), z3.BitVecVal(size, 32)) for m in (old, new))
    claim = p.Claim("ensures", [p.REGION[word], 8, *range(len(v))], ["x"] * len(v), ["x"] * len(v), (), False)
    truths.append(truth)
    if (p.solve(z3.Not(claim.ask(now, entry)))[0] == "no") != truth:
        wrong.append((word, v))
    if truth:
        # Taking a true promise for granted must leave the memory as it is.
        known = claim.assume(now, entry)
        if not z3.is_true(z3.simplify(known)) or [z3.simplify(now.memory(z3.BitVecVal(x, 32))).as_long() for x in at] != new:
            wrong.append((word, v, "assumed"))
check(f"{len(truths)} questions about stretches of memory are answered right, {sum(truths)} with yes {wrong[:4] or ''}", not wrong and 80 < sum(truths) < 380)

# ---- against NEos's interpreter ----
if len(sys.argv) > 1:
    def kernel(module, calls):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "m.nb").write_text(module)
            out = subprocess.run([sys.argv[1], Path(d) / "m.nb"], input="".join(" ".join(map(str, c)) + "\n" for c in calls), capture_output=True, text=True)
        lines = [l for l in out.stdout.split("\n") if l]
        assert len(lines) == len(calls), (len(lines), len(calls), out.stdout[:300], out.stderr[:300])
        return [int(m[1]) if (m := re.search(r"= (-?\d+)$", l)) else None for l in lines]

    def ours(module, name, args):
        """What the tool thinks a function gives for these numbers, or None if the module stops."""
        function = module.functions[name]
        number = lambda v: z3.BitVecVal(v, 32)
        view = p.View([number(a) for a in args] + [number(0)] * (len(function.names) - len(args)), [number(0)] * len(module.globals),
                      p.remember(lambda x: z3.BitVecVal(0, 8)), number(module.pages * p.PAGE))
        walk = p.Walk(module)
        ways = walk.run(function.code, p.State(function, view, view, []))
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
            if random.random() < .35:
                address = random.choice(["push 0", "push 1", "push 2", "push 4", "push 6", "get a", "push 65532", "push 65530"] + ["push 65533", "push -1"] * (random.random() < .1))
                offset = random.choice(["", "", "", " 1", " 4"]) if "655" not in address else ""
                out.append(random.choice([f"{address} {value()} {random.choice(list(p.STORES))}{offset}", f"{address} {random.choice(list(p.LOADS))}{offset} set {random.choice('abxy')}",
                                          f"{value()} global_set {random.choice('gh')}", f"global_get {random.choice('gh')} set {random.choice('xy')}",
                                          f"{value()} {value()} call help set {random.choice('xy')}", f"{value()} call note"]))
                continue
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
    # Every run starts from the same globals and memory, and the answer mixes in what is left of them.
    first = "push 5 global_set g push -3 global_set h " + " ".join(f"push {k} push 0 store" for k in (0, 4, 8, 12, 65524, 65528, 65532))
    last = "get x get y xor get a add global_get g push 3 mul add global_get h xor " + " ".join(
        f"push {k} load push {m} mul add" for k, m in ((0, 7), (4, 11), (8, 13), (12, 17), (65528, 19), (65532, 23)))
    codes |= {f"r{i}": f"{first}\n  {program(2, 0, 0)}\n  {last}" for i in range(120)}
    calls += [(f"r{i}", random.choice(EDGE), random.choice(EDGE + [random.randint(LOW, HIGH)])) for i in range(120) for _ in range(4)]
    head = "  param a\n  param b\n  local x\n  local y\n  "
    text = ("// memory: 1\nglobal g 0\nglobal h 0\nfunc help -> i32\n  param a\n  param b\n  get a get b lt if get a global_get g add return end push 0 load get b sub\nend\n"
            "func note\n  param v\n  push 4 get v store16 1 get v global_set h\nend\n"
            + "\n".join(f"export func {n} -> i32\n{head}{c}\nend\n" for n, c in codes.items()))
    theirs = kernel(text, calls)
    module = p.Module(text)
    assert not module.trouble, module.trouble
    mine = [ours(module, n, (a, b)) for n, a, b in calls]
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
