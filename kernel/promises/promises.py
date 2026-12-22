#!/usr/bin/env python3
"""Promises in .nb functions: turns them into numbers and back, and proves them.

    promises.py numbers FILE   write the file with its promises as numbers
    promises.py words FILE     write it with its promises as words
    promises.py prove FILE     prove each function's promises for every input (needs z3-solver)
    promises.py questions      list the questions and their numbers

README.md describes the four promises: requires, ensures, keeps and shrinks.
"""
import re
import sys

# NEos's own numbers, from nb/nb_emit_bytecode.c.
COMPARE = {"eq": 20, "ne": 21, "lt": 22, "gt": 23, "le": 24, "ge": 25, "eqz": 26, "lt_u": 27, "gt_u": 28, "le_u": 29, "ge_u": 36}
MATHS = {"add": 10, "sub": 11, "mul": 12, "div": 13, "mod": 14, "div_u": 15, "mod_u": 16,
         "and": 30, "or": 31, "xor": 32, "shl": 33, "shr": 34, "shr_u": 35}
QUESTION = {**COMPARE, **MATHS}
NUMBER = {"push": 1, "get": 3, "select": 59, **QUESTION}
WORD = {number: word for word, number in NUMBER.items()}
PUSH, GET = 1, 3
# Where a value is: a parameter or local by its place from 0, or one of these.
CONSTANT, ANSWER, BEFORE = -1, -2, -3
SPECIAL = {"number": CONSTANT, "answer": ANSWER, "before": BEFORE}

FUNCTION = re.compile(r"^(?:export )?func (\w+)(.*?)^end\b", re.S | re.M)
PROMISE = re.compile(r"^([ \t]*// (requires|ensures|keeps|shrinks)[ \t]+)(.*?)[ \t]*$", re.M)
# A line that was surely meant as a promise, but isn't written as one. Passing over it in silence would be wrong.
STRAY = re.compile(r"//[ \t]*(requires|ensures|keeps|shrinks)\b[ \t:]*(-?\d|(get|push|" + "|".join(QUESTION) + r")\s)"
                   r"|^[ \t]*//[ \t]*(requires|ensures|keeps|shrinks)[ \t:]*$", re.I)
PATHS = 400
SECONDS = 10


class Refused(Exception):
    """A promise isn't a proper one."""


class NotTried(Exception):
    """The code has something that this tool doesn't know."""


# ---- words and numbers ------------------------------------------------------------------------------------------

def names_of(body):
    """The names of the parameters, and of the parameters and locals."""
    code = re.sub(r"//.*", "", body)
    params = re.findall(r"\bparam\s+(\w+)", code)
    return params, params + re.findall(r"\blocal\s+(\w+)", code)


def whole(token):
    try:
        return int(token, 0)
    except ValueError:
        raise Refused(f"'{token}' isn't a number")


def to_numbers(text, names):
    """A promise as numbers, from words or from numbers."""
    tokens = text.split()
    if not tokens:
        raise Refused("it is empty")
    if re.fullmatch(r"-?\d+", tokens[0]):
        return [whole(t) for t in tokens]

    def place():
        if not tokens:
            raise Refused("something is missing at the end")
        token = tokens.pop(0)
        if token == "number":
            return [CONSTANT, whole(tokens.pop(0) if tokens else "")]
        if token == "before":
            return [BEFORE] + place()
        if token == "answer":
            return [ANSWER]
        if token not in names:
            raise Refused(f"there is no '{token}' here")
        return [names.index(token)]
    out = []
    if tokens[0] in ("push", "get"):
        while tokens:
            word = tokens.pop(0)
            if word not in NUMBER:
                raise Refused(f"'{word}' isn't a word for promises")
            out.append(NUMBER[word])
            if word == "push":
                out.append(whole(tokens.pop(0) if tokens else ""))
            elif word == "get":
                out += place()
        return out
    word = tokens.pop(0)
    if word not in QUESTION:
        raise Refused(f"'{word}' isn't a question")
    out = [QUESTION[word], whole(tokens.pop(0) if tokens else "")]
    while tokens:
        out += place()
    return out


class Reader:
    def __init__(self, numbers):
        self.numbers, self.at = numbers, 0

    def more(self):
        return self.at < len(self.numbers)

    def next(self):
        if not self.more():
            raise Refused("something is missing at the end")
        self.at += 1
        return self.numbers[self.at - 1]

    def place(self):
        """(kind, value): a constant, the answer, a value from before the call, or a value now."""
        n = self.next()
        if n == CONSTANT:
            return CONSTANT, self.next()
        if n == ANSWER:
            return ANSWER, None
        if n == BEFORE:
            n = self.next()
            if n < 0:
                raise Refused("only a parameter has a value from before the call")
            return BEFORE, n
        if n < 0:
            raise Refused(f"{n} isn't a place")
        return GET, n


def parse(numbers):
    """("steps", [(word, place)]) or ("question", word, size, [place])."""
    read = Reader(numbers)
    if numbers[0] in (PUSH, GET):
        steps = []
        while read.more():
            word = WORD.get(read.next())
            if word is None:
                raise Refused(f"{numbers[read.at - 1]} isn't a number for promises")
            steps.append((word, (CONSTANT, read.next()) if word == "push" else read.place() if word == "get" else None))
        return "steps", steps
    word = WORD.get(read.next())
    if word not in QUESTION:
        raise Refused(f"{numbers[0]} isn't a question")
    size = read.next()
    if size not in (32, 64):
        raise Refused(f"the size is 32 or 64, not {size}")
    places = []
    while read.more():
        places.append(read.place())
    return "question", word, size, places


def to_words(numbers, names):
    for name in names:
        if name in SPECIAL:
            raise Refused(f"'{name}' can't be the name of a value here")

    def place(p):
        kind, value = p
        if kind == CONSTANT:
            return f"number {value}"
        if kind == ANSWER:
            return "answer"
        if value >= len(names):
            raise Refused(f"there is no place {value} here")
        return ("before " if kind == BEFORE else "") + names[value]
    promise = parse(numbers)
    if promise[0] == "steps":
        return " ".join(w if p is None else f"push {p[1]}" if w == "push" else f"get {place(p)}" for w, p in promise[1])
    return " ".join([promise[1], str(promise[2])] + [place(p) for p in promise[3]])


def convert(text, numbers):
    def function(match):
        names = names_of(match[2])[1]

        def promise(line):
            try:
                n = to_numbers(line[3], names)
                words = to_words(n, names)
            except Refused as why:
                raise Refused(f"{match[1]}: '{line[2]} {line[3]}': {why}")
            return line[1] + (" ".join(map(str, n)) if numbers else words)
        return PROMISE.sub(promise, match[0])
    return FUNCTION.sub(function, text)


# ---- what the words mean ----------------------------------------------------------------------------------------

def flag(condition):
    import z3
    return z3.If(condition, z3.BitVecVal(1, 32), z3.BitVecVal(0, 32))


def apply(word, a, b):
    """What a word gives. Both sizes have the same meaning; a compare always gives a 32-bit 0 or 1."""
    import z3
    bits = a.size() - 1
    return {
        "eqz": lambda: flag(a == 0),
        "eq": lambda: flag(a == b), "ne": lambda: flag(a != b), "lt": lambda: flag(a < b), "gt": lambda: flag(a > b),
        "le": lambda: flag(a <= b), "ge": lambda: flag(a >= b), "lt_u": lambda: flag(z3.ULT(a, b)),
        "gt_u": lambda: flag(z3.UGT(a, b)), "le_u": lambda: flag(z3.ULE(a, b)), "ge_u": lambda: flag(z3.UGE(a, b)),
        "add": lambda: a + b, "sub": lambda: a - b, "mul": lambda: a * b,
        "div": lambda: a / b, "mod": lambda: z3.SRem(a, b), "div_u": lambda: z3.UDiv(a, b), "mod_u": lambda: z3.URem(a, b),
        "and": lambda: a & b, "or": lambda: a | b, "xor": lambda: a ^ b,
        "shl": lambda: a << (b & bits), "shr": lambda: a >> (b & bits), "shr_u": lambda: z3.LShR(a, b & bits)}[word]()


def allowed(word, a, b):
    """When NEos doesn't stop the module at this word."""
    import z3
    if word in ("mod", "div_u", "mod_u"):
        return b != 0
    if word == "div":
        return z3.And(b != 0, z3.Not(z3.And(a == 1 << (a.size() - 1), b == -1)))
    return z3.BoolVal(True)


class Claim:
    """A promise, ready to be asked of the values at some point in a function."""

    def __init__(self, kind, numbers, params, names):
        self.kind, self.params, self.names = kind, params, names
        self.promise = parse(numbers)
        self.outside = kind in ("requires", "ensures")
        places = [p for _, p in self.promise[1] if p] if self.promise[0] == "steps" else self.promise[3]
        self.speaks_of_answer = (ANSWER, None) in places
        if self.speaks_of_answer and kind != "ensures":
            raise Refused("only ensures can speak of the answer")
        if self.promise[0] == "question":
            word, size = self.promise[1:3]
            self.needs = 1 if word == "eqz" else 2
            extra = len(places) - self.needs
            if extra not in ((0,) if kind == "shrinks" else (0, 1)):
                raise Refused(f"'{word}' needs {self.needs} values, and has {len(places)}")
            alone = extra == 0 and (kind in ("requires", "keeps") or self.speaks_of_answer)
            if alone and word not in COMPARE:
                raise Refused(f"'{word}' alone is neither true nor false")
            if kind == "ensures" and extra == 0 and not alone and size == 64 and word not in COMPARE:
                raise Refused("the answer has 32 bits, and this gives 64")

    def value(self, place, size, now, before, answer):
        import z3
        kind, at = place
        if kind == CONSTANT:
            if not -(1 << (size - 1)) <= at < 1 << size:
                raise Refused(f"{at} doesn't fit in {size} bits")
            return z3.BitVecVal(at, size)
        if kind == ANSWER:
            if size != 32:
                raise Refused("the answer has 32 bits")
            return answer
        count = len(self.params) if self.outside or kind == BEFORE else len(self.names)
        if at + size // 32 > count:
            raise Refused(f"there is no {size}-bit value at place {at}")
        # A caller knows only what it passed, so outside the function a parameter means that.
        values = before if self.outside or kind == BEFORE else now
        return values[at] if size == 32 else z3.Concat(values[at + 1], values[at])

    def ask(self, now, before, answer=None):
        """Whether it holds, or for `shrinks` the value that shrinks."""
        import z3
        proper = []
        if self.promise[0] == "steps":
            stack = []
            for word, place in self.promise[1]:
                if place:
                    stack.append(self.value(place, 32, now, before, answer))
                    continue
                count = {"eqz": 1, "select": 3}.get(word, 2)
                if len(stack) < count:
                    raise Refused(f"'{word}' has too few values")
                args = stack[-count:]
                del stack[-count:]
                if word == "select":
                    stack.append(z3.If(args[2] != 0, args[0], args[1]))
                else:
                    a, b = (args + [None])[:2]
                    proper.append(allowed(word, a, b))
                    stack.append(apply(word, a, b))
            if len(stack) != 1:
                raise Refused(f"it leaves {len(stack)} values, and should leave 1")
            return (stack[0], z3.And(proper)) if self.kind == "shrinks" else z3.And(stack[0] == 1, *proper)
        _, word, size, places = self.promise
        args = [self.value(p, size, now, before, answer) for p in places[:self.needs]]
        a, b = (args + [None])[:2]
        proper.append(allowed(word, a, b))
        gives = apply(word, a, b)
        if self.kind == "shrinks":
            return gives, z3.And(proper)
        if len(places) > self.needs:
            target = self.value(places[-1], gives.size(), now, before, answer)
        elif self.kind == "ensures" and not self.speaks_of_answer:
            target = answer
        else:
            target = z3.BitVecVal(1, 32)
        return z3.And(target == gives, *proper)


# ---- the code ---------------------------------------------------------------------------------------------------

class Loop:
    def __init__(self):
        self.keeps, self.shrinks, self.body = [], [], []


def read_code(body, params, names):
    """The function's promises, and its code as nested lists."""
    header, _, rest = body.partition("\n")
    if header.split("//")[0].split() != ["->", "i32"]:
        raise NotTried("it has to give an i32")
    outer = {"requires": [], "ensures": []}
    code = []
    # Each open part: (its kind, the list being filled, its Loop, whether an instruction has come yet)
    opened = [["func", code, None, False]]
    for line in rest.split("\n"):
        promise = PROMISE.match(line)
        if promise:
            kind = promise[2]
            claim = Claim(kind, to_numbers(promise[3], names), params, names)
            top = opened[-1]
            if kind in outer:
                if len(opened) > 1 or top[3]:
                    raise Refused(f"{kind} goes before the code")
                outer[kind].append(claim)
            elif top[0] != "loop" or top[3]:
                raise Refused(f"{kind} goes right after 'loop'")
            else:
                getattr(top[2], kind).append(claim)
            continue
        if STRAY.search(line):
            raise Refused(f"a promise has a line of its own, like '// ensures ..': {line.strip()}")
        tokens = line.split("//")[0].split()
        while tokens:
            word = tokens.pop(0)
            if word in ("param", "local"):
                if not tokens or opened[-1][3] or len(opened) > 1:
                    raise NotTried(f"it has an odd '{word}'")
                tokens.pop(0)
                continue
            opened[-1][3] = True
            here = opened[-1][1]
            if word == "loop":
                loop = Loop()
                here.append(("loop", loop))
                opened.append(["loop", loop.body, loop, False])
            elif word == "block":
                here.append(("block", []))
                opened.append(["block", here[-1][1], None, False])
            elif word == "if":
                here.append(("if", [], []))
                opened.append(["if", here[-1][1], here[-1][2], False])
            elif word == "else":
                if opened[-1][0] != "if":
                    raise NotTried("it has an 'else' without an 'if'")
                opened[-1] = ["else", opened[-1][2], None, False]
            elif word == "end":
                if len(opened) == 1:
                    raise NotTried("it has an extra 'end'")
                opened.pop()
            elif word in ("push", "get", "set", "tee", "branch", "jump"):
                arg = tokens.pop(0) if tokens else ""
                if word in ("get", "set", "tee"):
                    if arg not in names:
                        raise NotTried(f"it has '{word} {arg}'")
                    here.append((word, names.index(arg)))
                else:
                    try:
                        here.append((word, int(arg, 0)))
                    except ValueError:
                        raise NotTried(f"it has '{word} {arg}'")
                    if word != "push" and not 0 <= here[-1][1] < len(opened) - 1:
                        raise NotTried(f"it has '{word} {arg}', which leads nowhere")
            elif word in QUESTION or word in ("select", "drop", "dup", "nop", "return"):
                here.append((word, None))
            else:
                raise NotTried(f"it has '{word}'")
            if len(opened) > 32:
                raise NotTried("it is nested deeper than NEos allows")
    if len(opened) != 1:
        raise NotTried("an 'end' is missing")
    return outer, code


def assigned(code):
    for step in code:
        if step[0] in ("set", "tee"):
            yield step[1]
        elif step[0] == "loop":
            yield from assigned(step[1].body)
        elif step[0] in ("block", "if"):
            for part in step[1:]:
                yield from assigned(part)


class State:
    """One way through the code: its values, and what is known on the way."""

    def __init__(self, stack, values, known, floor=0, in_loop=False):
        self.stack, self.values, self.known, self.floor, self.in_loop = stack, values, known, floor, in_loop

    def copy(self, *known):
        return State(self.stack[:], self.values[:], self.known + list(known), self.floor, self.in_loop)

    def pop(self):
        # NEos leaves the stack alone at a jump, so a loop may not touch what was there before it.
        if len(self.stack) <= self.floor:
            raise NotTried("a word takes a value that isn't there, or that is from outside its loop")
        return self.stack.pop()


class Walk:
    """Goes every way through the code, and collects what has to be true."""

    def __init__(self, names, before):
        self.names, self.before = names, before
        self.goals = []        # (what it is, state, what has to be true)
        self.ends = True       # whether every loop says why it ends
        self.count = 0

    def run(self, code, state):
        """Where each way leads: ("next" | "return" | a number of levels to leave, state)."""
        states, out = [state], []
        for step in code:
            following = []
            for s in states:
                for where, after in self.step(step, s):
                    (following if where == "next" else out).append(after if where == "next" else (where, after))
            states = following
            if len(states) + len(out) > PATHS:
                raise NotTried("there are too many ways through it")
        return out + [("next", s) for s in states]

    def step(self, step, s):
        import z3
        word = step[0]
        if word == "loop":
            return self.loop(step[1], s)
        if word == "block":
            return self.leave(self.run(step[1], s))
        if word == "if":
            condition = s.pop()
            return self.leave(self.run(step[1], s.copy(condition != 0)) + self.run(step[2], s.copy(condition == 0)))
        arg = step[1]
        if word == "return":
            return [("return", s)]
        if word == "jump":
            return [(arg, s)]
        if word == "branch":
            condition = s.pop()
            return [(arg, s.copy(condition != 0)), ("next", s.copy(condition == 0))]
        if word == "push":
            s.stack.append(z3.BitVecVal(arg, 32))
        elif word == "get":
            s.stack.append(s.values[arg])
        elif word == "set":
            s.values[arg] = s.pop()
        elif word == "tee":
            s.values[arg] = s.pop()
            s.stack.append(s.values[arg])
        elif word == "drop":
            s.pop()
        elif word == "dup":
            a = s.pop()
            s.stack += [a, a]
        elif word == "select":
            c, b, a = s.pop(), s.pop(), s.pop()
            s.stack.append(z3.If(c != 0, a, b))
        elif word != "nop":
            b = None if word == "eqz" else s.pop()
            a = s.pop()
            if word in ("div", "mod", "div_u", "mod_u"):
                self.goals.append((f"'{word}' never stops the module", s.copy(), allowed(word, a, b)))
                s.known.append(allowed(word, a, b))
            s.stack.append(apply(word, a, b))
        return [("next", s)]

    @staticmethod
    def leave(ways):
        return [("next" if where == 0 else where - 1 if isinstance(where, int) else where, s) for where, s in ways]

    def loop(self, loop, s):
        import z3
        self.count += 1
        if len(loop.shrinks) > 1:
            raise Refused("a loop has one shrinks")
        for keeps in loop.keeps:
            self.goals.append(("keeps, at the start", s, keeps.ask(s.values, self.before)))
        # Any round at all: whatever the loop sets could be anything that `keeps` allows.
        inside = s.copy()
        for at in set(assigned(loop.body)):
            inside.values[at] = z3.BitVec(f"{self.names[at]}!{self.count}", 32)
        inside.in_loop, inside.floor = True, len(s.stack)
        first = inside.values[:]
        inside.known += [k.ask(first, self.before) for k in loop.keeps]
        out = []
        for where, after in self.run(loop.body, inside):
            if where != 0:
                after.floor = s.floor
                out.append((where - 1 if isinstance(where, int) else where, after))
                continue
            if len(after.stack) != len(s.stack):
                raise NotTried("a loop leaves something on the stack each round")
            for keeps in loop.keeps:
                self.goals.append(("keeps, after one more round", after, keeps.ask(after.values, self.before)))
            if not loop.shrinks:
                self.ends = False
            for shrinks in loop.shrinks:
                (old, fine), (new, fine2) = (shrinks.ask(v, self.before) for v in (first, after.values))
                self.goals.append(("shrinks", after, z3.And(z3.ULT(new, old), fine, fine2)))
        return out


# ---- the proof --------------------------------------------------------------------------------------------------

def solve(*claims):
    """"yes" with values, "no", or "unknown": whether all of this can be true at once."""
    import z3
    solver = z3.Solver()
    solver.set("timeout", SECONDS * 1000)
    solver.add(*claims)
    found = solver.check()
    return ("yes", solver.model()) if found == z3.sat else ("no" if found == z3.unsat else "unknown", None)


def prove(body):
    """(verdict, detail) for one function."""
    import z3
    params, names = names_of(body)
    if len(set(names)) != len(names):
        raise NotTried("two values have the same name")
    outer, code = read_code(body, params, names)
    if not outer["ensures"]:
        raise Refused("it has no ensures")
    before = [z3.BitVec(n, 32) for n in params]
    start = before + [z3.BitVecVal(0, 32)] * (len(names) - len(params))
    given = [r.ask(before, before) for r in outer["requires"]]
    found = solve(*given)[0]
    if found == "no":
        return "NEVER TRUE", "no call could keep what it requires"
    # A promise that no answer could break is worth nothing.
    answer = z3.BitVec("answer", 32)
    for ensures in outer["ensures"]:
        if solve(*given, z3.Not(ensures.ask(before, before, answer)))[0] == "no":
            return "SAYS NOTHING", "no answer could break an ensures"

    walk = Walk(names, before)
    for where, s in walk.run(code, State([], start, given)):
        if len(s.stack) < 1:
            raise NotTried("it can end without an answer")
        for ensures in outer["ensures"]:
            walk.goals.append(("ensures", s, ensures.ask(before, before, s.stack[-1])))
    unknown = None
    for what, s, goal in walk.goals:
        found, model = solve(*s.known, z3.Not(goal))
        if found == "unknown":
            unknown = unknown or what
        elif found == "yes":
            say = lambda v: model.eval(v, True).as_signed_long()
            case = [f"{n} = {say(v)}" for n, v in zip(params, before)]
            if s.in_loop or what.startswith("keeps"):
                changed = [f"{n} = {say(v)}" for n, v in zip(names, s.values) if not any(v.eq(b) for b in before)]
                return "NOT PROVED", (f"{what} fails: the code is wrong, or keeps says the wrong thing or too little. "
                                      f"Look at {', '.join(case)}" + (f", then {', '.join(changed)}" if changed else ""))
            gives = f" gives {say(s.stack[-1])}" if what == "ensures" else ""
            return "BROKEN", f"{what} fails: {', '.join(case) or 'every call'}{gives}"
    if unknown:
        return "NOT SETTLED", f"the solver gave up on: {unknown}"
    if not walk.ends:
        return "IF IT ENDS", "proved for every input, but a loop has no shrinks, so it might never end"
    return "PROVED", "for every input" + (" that it requires" if given else "")


def verdicts(text):
    """(name, verdict, detail) for each function that has a promise."""
    for line in FUNCTION.sub("", text).split("\n"):
        if STRAY.search(line):
            yield "outside", "REFUSED", f"a promise goes inside its function: {line.strip()}"
    for match in FUNCTION.finditer(text):
        if PROMISE.search(match[2]) or STRAY.search(match[2]):
            try:
                yield (match[1], *prove(match[2]))
            except Refused as why:
                yield match[1], "REFUSED", str(why)
            except NotTried as why:
                yield match[1], "NOT TRIED", str(why)


def main():
    if sys.argv[1:] == ["questions"]:
        for word, number in sorted(QUESTION.items(), key=lambda q: q[1]):
            print(f"{number:3} {word}")
        return
    if len(sys.argv) != 3 or sys.argv[1] not in ("numbers", "words", "prove"):
        sys.exit(__doc__)
    text = open(sys.argv[2], encoding="utf-8").read()
    if sys.argv[1] != "prove":
        try:
            sys.stdout.write(convert(text, sys.argv[1] == "numbers"))
        except Refused as why:
            sys.exit(f"promises.py: {why}")
        return
    results = list(verdicts(text))
    for name, verdict, detail in results:
        print(f"{verdict:12} {name}: {detail}")
    if not results:
        print("There are no promises in it.")
    sys.exit(0 if results and all(v == "PROVED" for _, v, _ in results) else 1)


if __name__ == "__main__":
    main()
