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
# Questions about stretches of memory. NB has no words for them, so their numbers are beyond NEos's. Their size is 8, for bytes.
REGION = {"only": 100, "filled": 101, "copied": 102, "inside": 103, "apart": 104}
REGION_NEEDS = {"filled": 3, "copied": 3, "inside": 2, "apart": 4}
NUMBER = {"push": 1, "get": 3, "select": 59, **QUESTION}
WORD = {number: word for word, number in {**NUMBER, **REGION}.items()}
PUSH, GET = 1, 3
# Where a value is: a parameter or local by its place from 0, or one of these.
CONSTANT, ANSWER, BEFORE, GLOBAL, AT, BYTE = -1, -2, -3, -4, -5, -6
SPECIAL = {"number": CONSTANT, "answer": ANSWER, "before": BEFORE, "global": GLOBAL, "at": AT, "byte": BYTE}
LOADS = {"load": 4, "load16": 2, "load8": 1}
STORES = {"store": 4, "store16": 2, "store8": 1}

FUNCTION = re.compile(r"^(?:export )?func (\w+)(.*?)^end\b", re.S | re.M)
PROMISE = re.compile(r"^([ \t]*// (requires|ensures|keeps|shrinks)[ \t]+)(.*?)[ \t]*$", re.M)
# A line that was surely meant as a promise, but isn't written as one. Passing over it in silence would be wrong.
STRAY = re.compile(r"//[ \t]*(requires|ensures|keeps|shrinks)\b[ \t:]*(-?\d|(get|push|" + "|".join([*QUESTION, *REGION]) + r")\s)"
                   r"|^[ \t]*//[ \t]*(requires|ensures|keeps|shrinks)[ \t:]*$", re.I)
PATHS = 400
PAGE, MOST_PAGES = 65536, 1024     # nb/nb_mem_core.h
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


def globals_of(text):
    return re.findall(r"^\s*global\s+(\w+)", re.sub(r"//.*", "", text), re.M)


def whole(token):
    try:
        return int(token, 0)
    except ValueError:
        raise Refused(f"'{token}' isn't a number")


def to_numbers(text, names, global_names=()):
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
        if token in SPECIAL and token in names:
            raise Refused(f"'{token}' is a value's name here, and a word for promises: use its number")
        if token == "number":
            return [CONSTANT, whole(tokens.pop(0) if tokens else "")]
        if token == "answer":
            return [ANSWER]
        if token == "global":
            name = tokens.pop(0) if tokens else ""
            if name not in global_names:
                raise Refused(f"there is no global '{name}'")
            return [GLOBAL, list(global_names).index(name)]
        if token in SPECIAL:
            return [SPECIAL[token]] + place()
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
    if word not in QUESTION and word not in REGION:
        raise Refused(f"'{word}' isn't a question")
    out = [{**QUESTION, **REGION}[word], whole(tokens.pop(0) if tokens else "")]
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
        """(kind, value). The value is a number, or for before, at and byte the place that they are about."""
        n = self.next()
        if n in (CONSTANT, GLOBAL):
            value = self.next()
            if n == GLOBAL and value < 0:
                raise Refused(f"there is no global {value}")
            return n, value
        if n == ANSWER:
            return ANSWER, None
        if n in (BEFORE, AT, BYTE):
            inner = self.place()
            if n == BEFORE and (inner[0] in (CONSTANT, ANSWER) or BEFORE in kinds(inner)):
                raise Refused("'before' is for a parameter, a global or memory")
            return n, inner
        if n < 0:
            raise Refused(f"{n} isn't a place")
        return GET, n


def kinds(place):
    """The kinds of a place, from the outside in."""
    kind, value = place
    return [kind] + (kinds(value) if isinstance(value, tuple) else [])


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
    if word not in QUESTION and word not in REGION:
        raise Refused(f"{numbers[0]} isn't a question")
    size = read.next()
    if size not in ((8,) if word in REGION else (32, 64)):
        raise Refused(f"the size of '{word}' can't be {size}")
    places = []
    while read.more():
        places.append(read.place())
    return "question", word, size, places


def to_words(numbers, names, global_names=()):
    def place(p):
        kind, value = p
        if kind == CONSTANT:
            return f"number {value}"
        if kind == ANSWER:
            return "answer"
        if kind == GLOBAL:
            if value >= len(global_names):
                raise Refused(f"there is no global {value}")
            return f"global {global_names[value]}"
        if kind != GET:
            return f"{ {BEFORE: 'before', AT: 'at', BYTE: 'byte'}[kind]} {place(value)}"
        if value >= len(names):
            raise Refused(f"there is no place {value} here")
        if names[value] in SPECIAL:
            raise Refused(f"'{names[value]}' is a value's name here, and a word for promises, so this has to stay a number")
        return names[value]
    promise = parse(numbers)
    if promise[0] == "steps":
        return " ".join(w if p is None else f"push {p[1]}" if w == "push" else f"get {place(p)}" for w, p in promise[1])
    return " ".join([promise[1], str(promise[2])] + [place(p) for p in promise[3]])


def convert(text, numbers):
    global_names = globals_of(text)

    def function(match):
        names = names_of(match[2])[1]

        def promise(line):
            try:
                n = to_numbers(line[3], names, global_names)
                words = to_words(n, names, global_names)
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


def word_at(memory, address, count):
    """The bytes from an address on, lowest first, as a 32-bit value (64-bit for 8 bytes)."""
    import z3
    parts = [memory(address + k) for k in reversed(range(count))]
    whole_ = z3.Concat(*parts) if count > 1 else parts[0]
    return whole_ if count == 8 else z3.ZeroExt(32 - 8 * count, whole_) if count < 4 else whole_


def fits(address, length, size):
    """Whether this stretch lies inside the memory. An empty one always does."""
    import z3
    wide = lambda v: z3.ZeroExt(1, v)
    return z3.Or(length == 0, z3.ULE(wide(address) + wide(length), wide(size)))


def within(x, address, length):
    import z3
    return z3.ULT(x - address, length)


class View:
    """The values that a promise can speak of, at one moment."""

    def __init__(self, values, global_values, memory, size, answer=None):
        self.values, self.globals, self.memory, self.size, self.answer = values, global_values, memory, size, answer


class Claim:
    """A promise, ready to be asked of the values at some point in a function."""

    def __init__(self, kind, numbers, params, names, global_names=(), gives=True):
        self.kind, self.params, self.names, self.global_names = kind, params, names, global_names
        self.promise = parse(numbers)
        self.outside = kind in ("requires", "ensures", "before")
        self.is_value = kind in ("shrinks", "before")
        places = [p for _, p in self.promise[1] if p] if self.promise[0] == "steps" else self.promise[3]
        self.region = None
        self.speaks_of_answer = any(ANSWER in kinds(p) for p in places)
        if self.speaks_of_answer and (kind != "ensures" or not gives):
            raise Refused("there is no answer to speak of here")
        if self.promise[0] == "steps":
            return
        word, size = self.promise[1:3]
        if word in REGION:
            self.region = word
            if self.is_value:
                raise Refused(f"'{word}' isn't something that shrinks")
            if word in ("only", "copied") and kind == "requires":
                raise Refused(f"'{word}' compares with before the call, so it can't be required")
            if any(k in (AT, BYTE) for p in places for k in kinds(p)):
                raise Refused(f"'{word}' can't take its places from memory")
            if len(places) % 2 if word == "only" else len(places) != REGION_NEEDS[word]:
                raise Refused(f"'{word}' needs {'pairs of' if word == 'only' else REGION_NEEDS[word]} values, and has {len(places)}")
            return
        self.needs = 1 if word == "eqz" else 2
        extra = len(places) - self.needs
        if extra not in ((0,) if self.is_value else (0, 1)):
            raise Refused(f"'{word}' needs {self.needs} values, and has {len(places)}")
        self.alone = extra == 0 and (kind in ("requires", "keeps") or self.speaks_of_answer or not gives)
        if self.alone and not self.is_value and word not in COMPARE:
            raise Refused(f"'{word}' alone is neither true nor false")
        if kind == "ensures" and extra == 0 and not self.alone and size == 64 and word not in COMPARE:
            raise Refused("the answer has 32 bits, and this gives 64")

    def value(self, place, size, now, entry, proper):
        import z3
        kind, at = place
        if kind == CONSTANT:
            if not -(1 << (size - 1)) <= at < 1 << size:
                raise Refused(f"{at} doesn't fit in {size} bits")
            return z3.BitVecVal(at, size)
        if kind == BEFORE:
            return self.value(at, size, entry, entry, proper)
        if kind in (AT, BYTE):
            address = self.value(at, 32, now, entry, proper)
            count = 1 if kind == BYTE else size // 8
            # What lies past the end of the memory isn't there to speak of.
            proper.append(fits(address, z3.BitVecVal(count, 32), now.size))
            value = word_at(now.memory, address, count)
            return value if value.size() == size else z3.ZeroExt(size - value.size(), value)
        if kind == ANSWER:
            if size != 32:
                raise Refused("the answer has 32 bits")
            return now.answer
        if kind == GLOBAL:
            values, count, what = now.globals, len(self.global_names), "global"
        else:
            # A caller knows only what it passed, so outside the function a parameter means that.
            outside = self.outside or now is entry
            values, count, what = (entry if outside else now).values, len(self.params if outside else self.names), "value at place"
        if at + size // 32 > count:
            raise Refused(f"there is no {size}-bit {what} {at}")
        return values[at] if size == 32 else z3.Concat(values[at + 1], values[at])

    def parts(self, now, entry):
        """(its value, what has to hold for it to mean anything)"""
        import z3
        proper = []
        value = lambda place, size=32: self.value(place, size, now, entry, proper)
        if self.promise[0] == "steps":
            stack = []
            for word, place in self.promise[1]:
                if place:
                    stack.append(value(place))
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
            return (stack[0] if self.is_value else stack[0] == 1), z3.And(proper)
        _, word, size, places = self.promise
        if self.region:
            v = [value(p) for p in places]
            if word == "inside":
                return fits(v[0], v[1], now.size), z3.And(proper)
            if word == "apart":
                wide = [z3.ZeroExt(1, x) for x in v]
                return z3.Or(v[1] == 0, v[3] == 0, z3.ULE(wide[0] + wide[1], wide[2]), z3.ULE(wide[2] + wide[3], wide[0])), z3.And(proper)
            # "For every address": one address that nothing is known about stands for them all.
            x = z3.FreshConst(z3.BitVecSort(32), "address")
            if word == "only":
                return z3.Or(*(within(x, a, n) for a, n in zip(v[::2], v[1::2])), now.memory(x) == entry.memory(x)), z3.And(proper)
            proper.append(fits(v[0], v[1], now.size))
            if word == "copied":
                proper.append(fits(v[2], v[1], now.size))
            return z3.Implies(within(x, v[0], v[1]), now.memory(x) == self.source(v, entry)(x)), z3.And(proper)
        args = [value(p, size) for p in places[:self.needs]]
        a, b = (args + [None])[:2]
        proper.append(allowed(word, a, b))
        gives = apply(word, a, b)
        if self.is_value:
            return gives, z3.And(proper)
        if len(places) > self.needs:
            target = value(places[-1], gives.size())
        elif self.alone:
            target = z3.BitVecVal(1, 32)
        else:
            target = now.answer
        return target == gives, z3.And(proper)

    def source(self, v, entry):
        """What the bytes of a filled or copied stretch are."""
        import z3
        if self.region == "filled":
            return lambda x: z3.Extract(7, 0, v[2])
        return lambda x: entry.memory(v[2] + (x - v[0]))

    def ask(self, now, entry):
        """What has to be proved for this promise to hold."""
        import z3
        value, proper = self.parts(now, entry)
        return z3.And(value, proper)

    def assume(self, now, entry):
        """What is known once this promise holds. For whole stretches it changes what the view's memory gives instead."""
        import z3
        if self.region not in ("only", "filled", "copied"):
            return self.ask(now, entry)
        proper = []
        v = [self.value(p, 32, now, entry, proper) for p in self.promise[3]]
        memory = now.memory
        if self.region == "only":
            now.memory = remember(lambda x: z3.If(z3.Or(*(within(x, a, n) for a, n in zip(v[::2], v[1::2]))), memory(x), entry.memory(x)))
        else:
            source = self.source(v, entry)
            now.memory = remember(lambda x: z3.If(within(x, v[0], v[1]), source(x), memory(x)))
            proper.append(fits(v[0], v[1], now.size))
            if self.region == "copied":
                proper.append(fits(v[2], v[1], now.size))
        return z3.And(proper)


def remember(memory):
    """The same memory, but each address is worked out once."""
    import z3
    known = {}

    def read(address):
        address = z3.simplify(address)
        if address.get_id() not in known:
            known[address.get_id()] = (address, z3.simplify(memory(address)))
        return known[address.get_id()][1]
    return read


def any_memory(name):
    import z3
    array = z3.FreshConst(z3.ArraySort(z3.BitVecSort(32), z3.BitVecSort(8)), name)
    return remember(lambda x: z3.Select(array, x))


def assume_all(claims, view, entry):
    """What is known when all of these hold. The ones about whole stretches come first, since the others may read the memory."""
    late = [c for c in claims if c.region not in ("only", "filled", "copied")]
    early = sorted((c for c in claims if c not in late), key=lambda c: c.region != "only")
    return [c.assume(view, entry) for c in early + late]


# ---- the code ---------------------------------------------------------------------------------------------------

class Loop:
    def __init__(self):
        self.keeps, self.shrinks, self.body = [], [], []


class Function:
    """One function: its promises, and its code as nested lists."""

    def __init__(self, module, name, body):
        self.module, self.name = module, name
        self.params, self.names = names_of(body)
        self.claims = {"requires": [], "ensures": [], "shrinks": []}
        self.code = []
        self.calls = set()
        header, _, rest = body.partition("\n")
        header = header.split("//")[0].split()
        if header not in ([], ["->", "i32"]):
            raise NotTried(f"it has '{' '.join(header)}'")
        self.gives = bool(header)
        if len(set(self.names)) != len(self.names):
            raise NotTried("two values have the same name")
        self.read(rest)

    def claim(self, kind, text):
        import z3
        claim = Claim(kind, to_numbers(text, self.names, self.module.globals), self.params, self.names, self.module.globals, self.gives)
        # Asked once of nothing in particular, so that a promise that isn't a proper one is refused even if nothing uses it.
        some = lambda count: [z3.BitVecVal(0, 32)] * count
        view = lambda count: View(some(count), some(len(self.module.globals)), lambda x: z3.BitVecVal(0, 8), z3.BitVecVal(PAGE, 32), z3.BitVecVal(0, 32))
        claim.parts(view(len(self.names)), view(len(self.params)))
        return claim

    def read(self, text):
        # Each open part: [its kind, the list being filled, its Loop or its `else` list, whether an instruction has come yet]
        opened = [["func", self.code, None, False]]
        for line in text.split("\n"):
            promise = PROMISE.match(line)
            if promise:
                kind, top = promise[2], opened[-1]
                if len(opened) == 1 and not top[3] and kind in self.claims:
                    self.claims[kind].append(self.claim("before" if kind == "shrinks" else kind, promise[3]))
                elif kind in ("requires", "ensures"):
                    raise Refused(f"{kind} goes before the code")
                elif top[0] != "loop" or top[3]:
                    raise Refused(f"{kind} goes right after 'loop'")
                else:
                    getattr(top[2], kind).append(self.claim(kind, promise[3]))
                continue
            if STRAY.search(line):
                raise Refused(f"a promise has a line of its own, like '// ensures ..': {line.strip()}")
            tokens = line.split("//")[0].split()
            while tokens:
                word = tokens.pop(0)
                word = "mod_u" if word == "rem_u" else word     # NB has two spellings of it
                if word in ("param", "local"):
                    if not tokens or opened[-1][3] or len(opened) > 1:
                        raise NotTried(f"it has an odd '{word}'")
                    tokens.pop(0)
                    if tokens and tokens[0] == "i32":
                        tokens.pop(0)
                    continue
                opened[-1][3] = True
                self.word(word, tokens, opened)
                if len(opened) > 32:
                    raise NotTried("it is nested deeper than NEos allows")
        if len(opened) != 1:
            raise NotTried("an 'end' is missing")
        if len(self.claims["shrinks"]) > 1:
            raise Refused("a function has one shrinks")

    def word(self, word, tokens, opened):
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
        elif word in LOADS or word in STORES:
            here.append((word, whole(tokens.pop(0)) if tokens and re.fullmatch(r"-?\w*\d\w*", tokens[0]) and tokens[0][0] in "-0123456789" else 0))
        elif word in ("push", "get", "set", "tee", "branch", "jump", "global_get", "global_set", "call"):
            arg = tokens.pop(0) if tokens else ""
            lists = {"get": self.names, "set": self.names, "tee": self.names, "global_get": self.module.globals, "global_set": self.module.globals}
            if word == "call":
                self.calls.add(arg)
                here.append((word, arg))
            elif word in lists:
                if arg not in lists[word]:
                    raise NotTried(f"it has '{word} {arg}'")
                here.append((word, lists[word].index(arg)))
            else:
                if word == "push":
                    arg = self.module.constants.get(arg, arg)
                try:
                    here.append((word, int(arg, 0)))
                except ValueError:
                    raise NotTried(f"it has '{word} {arg}'")
                if word != "push" and not 0 <= here[-1][1] < len(opened) - 1:
                    raise NotTried(f"it has '{word} {arg}', which leads nowhere")
        elif word in QUESTION or word in ("select", "drop", "dup", "nop", "return", "mem_size"):
            here.append((word, None))
        else:
            raise NotTried(f"it has '{word}'")


class Module:
    def __init__(self, text):
        code = re.sub(r"//.*", "", text)
        self.text = text
        self.globals = globals_of(text)
        self.constants = dict(re.findall(r"^\s*const\s+(\w+)\s+(\S+)", code, re.M))
        pages = re.search(r"^// memory:[ \t]*(\d+)", text, re.M)
        self.pages = max(1, min(int(pages[1]), MOST_PAGES)) if pages else 1
        self.functions, self.trouble = {}, {}
        for match in FUNCTION.finditer(text):
            name = match[1]
            if name in self.functions or name in self.trouble:
                self.functions.pop(name, None)
                self.trouble[name] = NotTried("two functions have this name")
                continue
            try:
                self.functions[name] = Function(self, name, match[2])
            except (Refused, NotTried) as why:
                self.trouble[name] = why
        self.effects_ = {}

    def function(self, name):
        if name not in self.functions:
            raise NotTried(f"it calls '{name}', which {'has trouble: ' + str(self.trouble[name]) if name in self.trouble else 'is not in this file'}")
        return self.functions[name]

    def reached(self, name):
        """Every function of this file that a call of this one can lead to, by one call or more."""
        found, todo = set(), list(self.functions[name].calls) if name in self.functions else []
        while todo:
            n = todo.pop()
            if n not in found:
                found.add(n)
                todo += self.functions[n].calls if n in self.functions else []
        return found

    def effects(self, code):
        """(locals that it sets, globals that it sets, whether it stores), with everything that it calls."""
        local, global_, stores, calls = set(), set(), False, set()

        def look(code):
            nonlocal stores
            for step in code:
                if step[0] in ("set", "tee"):
                    local.add(step[1])
                elif step[0] == "global_set":
                    global_.add(step[1])
                elif step[0] in STORES:
                    stores = True
                elif step[0] == "call":
                    calls.add(step[1])
                elif step[0] == "loop":
                    look(step[1].body)
                elif step[0] in ("block", "if"):
                    for part in step[1:]:
                        look(part)
        look(code)
        mine = set(local)
        for name in set().union(calls, *(self.reached(c) for c in calls)):
            look(self.function(name).code)
        return mine, global_, stores


class State:
    """One way through the code: its values, and what is known on the way."""

    def __init__(self, function, view, entry, known, stack=(), floor=0, leans=()):
        self.function, self.view, self.entry, self.known = function, view, entry, known
        self.stack, self.floor, self.leans = list(stack), floor, tuple(leans)

    def copy(self, *known):
        v = self.view
        return State(self.function, View(v.values[:], v.globals[:], v.memory, v.size), self.entry, self.known + list(known),
                     self.stack, self.floor, self.leans)

    def pop(self):
        # NEos leaves the stack alone at a jump, so a loop may not touch what was there before it.
        if len(self.stack) <= self.floor:
            raise NotTried("a word takes a value that isn't there, or that is from outside its loop")
        return self.stack.pop()


class Walk:
    """Goes every way through one function, and collects what has to be true."""

    def __init__(self, module, root=None, root_entry=None):
        self.module, self.root, self.root_entry = module, root, root_entry
        self.goals = []        # (what it is, state, what has to be true)
        self.ends = True       # whether every loop and recursion says why it ends
        self.uses = set()      # the functions whose promises this relies on
        self.inside = []       # the functions being gone through in place of a call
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

    def must(self, what, s, goal):
        self.goals.append((what, s.copy(), goal))
        s.known.append(goal)

    def step(self, step, s):
        import z3
        word, view = step[0], s.view
        if word == "loop":
            return self.loop(step[1], s)
        if word == "block":
            return self.leave(self.run(step[1], s))
        if word == "if":
            condition = s.pop()
            return self.leave(self.run(step[1], s.copy(condition != 0)) + self.run(step[2], s.copy(condition == 0)))
        arg = step[1]
        if word == "call":
            return self.call(self.module.function(arg), s)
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
            s.stack.append(view.values[arg])
        elif word == "set":
            view.values[arg] = s.pop()
        elif word == "tee":
            view.values[arg] = s.pop()
            s.stack.append(view.values[arg])
        elif word == "global_get":
            s.stack.append(view.globals[arg])
        elif word == "global_set":
            view.globals[arg] = s.pop()
        elif word == "mem_size":
            s.stack.append(z3.UDiv(view.size, z3.BitVecVal(PAGE, 32)))
        elif word in LOADS or word in STORES:
            count = (LOADS if word in LOADS else STORES)[word]
            value = s.pop() if word in STORES else None
            address = z3.simplify(s.pop() + arg)
            self.must(f"'{word}' stays inside the memory", s, fits(address, z3.BitVecVal(count, 32), view.size))
            if word in LOADS:
                s.stack.append(word_at(view.memory, address, count))
            else:
                old = view.memory

                def new(x):
                    out = old(x)
                    for k in range(count):
                        out = z3.If(x == address + k, z3.Extract(8 * k + 7, 8 * k, value), out)
                    return out
                view.memory = remember(new)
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
                self.must(f"'{word}' never stops the module", s, allowed(word, a, b))
            s.stack.append(apply(word, a, b))
        return [("next", s)]

    @staticmethod
    def leave(ways):
        return [("next" if where == 0 else where - 1 if isinstance(where, int) else where, s) for where, s in ways]

    def anything(self, view, global_, stores):
        """After something unknown ran: its globals and the memory could be anything."""
        import z3
        self.count += 1
        for at in global_:
            view.globals[at] = z3.BitVec(f"{self.module.globals[at]}!{self.count}", 32)
        if stores:
            view.memory = any_memory("memory")

    def loop(self, loop, s):
        import z3
        if len(loop.shrinks) > 1:
            raise Refused("a loop has one shrinks")
        for keeps in loop.keeps:
            self.goals.append(("keeps, at the start", s.copy(), keeps.ask(s.view, s.entry)))
        # Any round at all: whatever the loop changes could be anything that `keeps` allows.
        inside = s.copy()
        local, global_, stores = self.module.effects(loop.body)
        self.anything(inside.view, global_, stores)
        for at in local:
            inside.view.values[at] = z3.BitVec(f"{s.function.names[at]}!{self.count}", 32)
        inside.floor, inside.leans = len(s.stack), s.leans + ("keeps",)
        inside.known += assume_all(loop.keeps, inside.view, s.entry)
        first = inside.copy().view
        out = []
        for where, after in self.run(loop.body, inside):
            if where != 0:
                after.floor = s.floor
                out.append((where - 1 if isinstance(where, int) else where, after))
                continue
            if len(after.stack) != len(s.stack):
                raise NotTried("a loop leaves something on the stack each round")
            for keeps in loop.keeps:
                self.goals.append(("keeps, after one more round", after, keeps.ask(after.view, s.entry)))
            if not loop.shrinks:
                self.ends = False
            for shrinks in loop.shrinks:
                (old, fine), (new, fine2) = (shrinks.parts(v, s.entry) for v in (first, after.view))
                self.goals.append(("shrinks", after, z3.And(z3.ULT(new, old), fine, fine2)))
        return out

    def call(self, callee, s):
        import z3
        args = [s.pop() for _ in callee.params][::-1]
        entry = View(args, s.view.globals[:], s.view.memory, s.view.size)
        for requires in callee.claims["requires"]:
            self.must(f"requires of {callee.name}", s, requires.ask(entry, entry))
        if not callee.claims["ensures"]:
            return self.go_through(callee, s, entry)
        self.uses.add(callee.name)
        if self.root and (callee is self.root or self.root.name in self.module.reached(callee.name)):
            self.recurse(callee, s, entry)
        # From here on, only what it ensures is known.
        after = View(args, s.view.globals[:], s.view.memory, s.view.size)
        _, global_, stores = self.module.effects([("call", callee.name)])
        self.anything(after, global_, stores)
        if callee.gives:
            after.answer = z3.BitVec(f"{callee.name}!{self.count}", 32)
            s.stack.append(after.answer)
        s.known += assume_all(callee.claims["ensures"], after, entry)
        s.view.globals, s.view.memory = after.globals, after.memory
        s.leans += (f"ensures of {callee.name}",)
        return [("next", s)]

    def recurse(self, callee, s, entry):
        """A call that can lead back here has to be about something smaller."""
        import z3
        if not callee.claims["shrinks"] or not self.root.claims["shrinks"]:
            self.ends = False
            return
        old, fine = self.root.claims["shrinks"][0].parts(self.root_entry, self.root_entry)
        new, fine2 = callee.claims["shrinks"][0].parts(entry, entry)
        wide = lambda v: z3.ZeroExt(64 - v.size(), v)
        self.goals.append(("shrinks", s.copy(), z3.And(z3.ULT(wide(new), wide(old)), fine, fine2)))

    def go_through(self, callee, s, entry):
        """A function without an ensures: its code takes the place of the call."""
        import z3
        if callee in self.inside or callee is self.root:
            raise NotTried(f"'{callee.name}' leads back to itself, so it needs an ensures")
        values = entry.values + [z3.BitVecVal(0, 32)] * (len(callee.names) - len(callee.params))
        self.inside.append(callee)
        out = []
        for _, after in self.run(callee.code, State(callee, View(values, s.view.globals[:], s.view.memory, s.view.size), entry, s.known[:], leans=s.leans)):
            back = s.copy()
            back.known, back.leans = after.known, after.leans
            back.view.globals, back.view.memory = after.view.globals, after.view.memory
            if callee.gives:
                if not after.stack:
                    raise NotTried(f"'{callee.name}' can end without an answer")
                back.stack.append(after.stack[-1])
            elif after.stack:
                raise NotTried(f"'{callee.name}' leaves something on the stack")
            out.append(("next", back))
        self.inside.pop()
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


def anywhere(module, function):
    """(the view at the start of any call, what is known of it)"""
    import z3
    size = z3.BitVec("memory size", 32)
    view = View([z3.BitVec(n, 32) for n in function.params], [z3.BitVec(f"global {n}", 32) for n in module.globals], any_memory("memory"), size)
    known = [z3.UGE(size, module.pages * PAGE), z3.ULE(size, MOST_PAGES * PAGE), z3.URem(size, z3.BitVecVal(PAGE, 32)) == 0]
    return view, known + assume_all(function.claims["requires"], view, view)


def prove(module, function):
    """(verdict, detail, the functions whose promises it relies on) for one function."""
    import z3
    ensures = function.claims["ensures"]
    if not ensures:
        return "NO ENSURES", "it's checked in place, wherever a function with an ensures calls it", set()
    entry, given = anywhere(module, function)
    if solve(*given)[0] == "no":
        return "NEVER TRUE", "no call could keep what it requires", set()
    # A promise that nothing could break is worth nothing.
    after, _ = anywhere(module, function)
    after.size, after.answer = entry.size, z3.BitVec("answer", 32)
    after.globals = [z3.BitVec(f"{n} after", 32) for n in module.globals]
    for claim in ensures:
        value, proper = claim.parts(after, entry)
        if solve(*given, proper, z3.Not(value))[0] == "no":
            return "SAYS NOTHING", "nothing that the function does could break an ensures", set()

    walk = Walk(module, function, entry)
    start = entry.values + [z3.BitVecVal(0, 32)] * (len(function.names) - len(function.params))
    first = State(function, View(start, entry.globals[:], entry.memory, entry.size), entry, given)
    for _, s in walk.run(function.code, first):
        if function.gives:
            if not s.stack:
                raise NotTried("it can end without an answer")
            s.view.answer = s.stack[-1]
        elif s.stack:
            raise NotTried("it leaves something on the stack")
        for claim in ensures:
            walk.goals.append(("ensures", s, claim.ask(s.view, entry)))
    unknown = None
    for what, s, goal in walk.goals:
        found, model = solve(*s.known, z3.Not(goal))
        if found == "unknown":
            unknown = unknown or what
        elif found == "yes":
            say = lambda v: model.eval(v, True).as_signed_long()
            case = [f"{n} = {say(v)}" for n, v in zip(function.params, entry.values)]
            where = "" if s.function is function else f" in {s.function.name}"
            if s.leans or what.startswith("keeps"):
                changed = [f"{n} = {say(v)}" for n, v in zip(s.function.names, s.view.values) if not any(v.eq(b) for b in entry.values)]
                leans = " or ".join(dict.fromkeys(s.leans or ("keeps",)))
                return "NOT PROVED", (f"{what} fails{where}: the code is wrong, or {leans} says the wrong thing or too little. "
                                      f"Look at {', '.join(case) or 'any call'}" + (f", then {', '.join(changed)}" if changed else "")), walk.uses
            gives = f" gives {say(s.stack[-1])}" if what == "ensures" and function.gives else ""
            return "BROKEN", f"{what} fails{where}: {', '.join(case) or 'every call'}{gives}", walk.uses
    if unknown:
        return "NOT SETTLED", f"the solver gave up on: {unknown}", walk.uses
    if not walk.ends:
        return "IF IT ENDS", "proved for every input, but a loop or a recursion has no shrinks, so it might never end", walk.uses
    return "PROVED", "for every input" + (" that it requires" if function.claims["requires"] else ""), walk.uses


def verdicts(text, wanted=None):
    """(name, verdict, detail) for each function that has a promise, or for one wanted."""
    if wanted is None:
        for line in FUNCTION.sub("", text).split("\n"):
            if STRAY.search(line):
                yield "outside", "REFUSED", f"a promise goes inside its function: {line.strip()}"
    module = Module(text)
    found = {}

    def find(name):
        if name not in found:
            try:
                if name in module.trouble:
                    raise module.trouble[name]
                found[name] = prove(module, module.functions[name])
            except Refused as why:
                found[name] = "REFUSED", str(why), set()
            except NotTried as why:
                found[name] = "NOT TRIED", str(why), set()
        return found[name]
    names = [m[1] for m in FUNCTION.finditer(text) if PROMISE.search(m[2]) or STRAY.search(m[2])]
    for name in dict.fromkeys(names) if wanted is None else [wanted]:
        verdict, detail, uses = find(name)
        if verdict in ("PROVED", "IF IT ENDS"):
            # A proof is worth no more than the promises that it relies on, all the way down.
            todo, seen = list(uses), set()
            while todo:
                n = todo.pop()
                if n not in seen:
                    seen.add(n)
                    todo += find(n)[2]
            weak = sorted(n for n in seen if found[n][0] != "PROVED")
            worse = [n for n in weak if found[n][0] != "IF IT ENDS"]
            if worse:
                verdict, detail = "RESTS ON", f"{', '.join(worse)}, which {'is' if len(worse) == 1 else 'are'}n't proved"
            elif weak:
                verdict, detail = "IF IT ENDS", f"proved for every input, but {', '.join(weak)} might never end"
        yield name, verdict, detail


def main():
    if sys.argv[1:] == ["questions"]:
        for word, number in sorted({**QUESTION, **REGION}.items(), key=lambda q: q[1]):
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
    good = [v for _, v, _ in results if v != "NO ENSURES"]
    sys.exit(0 if good and set(good) == {"PROVED"} else 1)


if __name__ == "__main__":
    main()
