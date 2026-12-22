#!/usr/bin/env python3
"""Promises (`// ensures`) in .nb functions: words to numbers, back, and proofs.

    promises.py numbers FILE   write the file with its promises as numbers
    promises.py words FILE     write it with its promises as words
    promises.py prove FILE     prove each promise for every input (needs z3-solver)

A promise is NB: the same words, with NEos's own number for each. It holds if it gives 1.
`get` is followed by a slot: the parameters from 0, and `result` is the slot after the last one.
"""
import re
import sys

# From nb/nb_emit_bytecode.c in NEos. Only words that change nothing are allowed in a promise.
NUMBER = {"push": 1, "get": 3, "add": 10, "sub": 11, "mul": 12, "eq": 20, "ne": 21, "lt": 22, "gt": 23, "le": 24,
          "ge": 25, "eqz": 26, "lt_u": 27, "gt_u": 28, "le_u": 29, "ge_u": 36, "and": 30, "or": 31, "xor": 32,
          "shl": 33, "shr": 34, "shr_u": 35, "select": 59}
WORD = {number: word for word, number in NUMBER.items()}
FUNCTION = re.compile(r"^(?:export )?func (\w+)(.*?)^end\b", re.S | re.M)
PROMISE = re.compile(r"^([ \t]*// ensures )(.*)$", re.M)


class Refused(Exception):
    pass


def slots_of(body):
    return re.findall(r"^\s*param (\w+)", body, re.M) + ["result"]


def to_numbers(text, slots):
    tokens = text.split()
    if tokens and re.fullmatch(r"\d+", tokens[0]):
        numbers = [int(t) for t in tokens]
        to_words(numbers, slots)
        return numbers
    out = []
    while tokens:
        word = tokens.pop(0)
        if word not in NUMBER:
            raise Refused(f"'{word}' isn't a word for promises")
        out.append(NUMBER[word])
        if word in ("push", "get"):
            if not tokens:
                raise Refused(f"'{word}' needs something after it")
            arg = tokens.pop(0)
            if word == "get" and arg not in slots:
                raise Refused(f"there is no '{arg}' here")
            out.append(slots.index(arg) if word == "get" else int(arg, 0))
    return out


def steps(numbers):
    """The numbers as (word, argument) pairs."""
    at = 0
    while at < len(numbers):
        word = WORD.get(numbers[at])
        if word is None:
            raise Refused(f"{numbers[at]} isn't a number for promises")
        at += 1
        arg = None
        if word in ("push", "get"):
            if at == len(numbers):
                raise Refused(f"'{word}' needs something after it")
            arg = numbers[at]
            at += 1
        yield word, arg


def to_words(numbers, slots):
    out = []
    for word, arg in steps(numbers):
        if word == "get" and not 0 <= arg < len(slots):
            raise Refused(f"there is no slot {arg} here")
        out.append(word if arg is None else f"{word} {slots[arg] if word == 'get' else arg}")
    return " ".join(out)


def convert(text, numbers):
    def function(match):
        slots = slots_of(match[2])

        def promise(line):
            n = to_numbers(line[2], slots)
            return line[1] + (" ".join(map(str, n)) if numbers else to_words(n, slots))
        return PROMISE.sub(promise, match[0])
    return FUNCTION.sub(function, text)


def run(code, slots):
    """What NB steps leave behind, for all values of the slots at once."""
    import z3
    flag = lambda c: z3.If(c, z3.BitVecVal(1, 32), z3.BitVecVal(0, 32))
    two = {"add": lambda a, b: a + b, "sub": lambda a, b: a - b, "mul": lambda a, b: a * b,
           "and": lambda a, b: a & b, "or": lambda a, b: a | b, "xor": lambda a, b: a ^ b,
           "shl": lambda a, b: a << (b & 31), "shr": lambda a, b: a >> (b & 31), "shr_u": lambda a, b: z3.LShR(a, b & 31),
           "eq": lambda a, b: flag(a == b), "ne": lambda a, b: flag(a != b), "lt": lambda a, b: flag(a < b),
           "gt": lambda a, b: flag(a > b), "le": lambda a, b: flag(a <= b), "ge": lambda a, b: flag(a >= b),
           "lt_u": lambda a, b: flag(z3.ULT(a, b)), "gt_u": lambda a, b: flag(z3.UGT(a, b)),
           "le_u": lambda a, b: flag(z3.ULE(a, b)), "ge_u": lambda a, b: flag(z3.UGE(a, b))}
    stack = []
    try:
        for word, arg in code:
            if word == "push":
                stack.append(z3.BitVecVal(arg, 32))
            elif word == "get":
                stack.append(slots[arg])
            elif word == "eqz":
                stack.append(flag(stack.pop() == 0))
            elif word == "select":
                c, b, a = stack.pop(), stack.pop(), stack.pop()
                stack.append(z3.If(c != 0, a, b))
            else:
                b, a = stack.pop(), stack.pop()
                stack.append(two[word](a, b))
    except IndexError:
        raise Refused("a word has too few values to work on")
    if len(stack) != 1:
        raise Refused(f"{len(stack)} values are left, and there should be 1")
    return stack[0]


def prove(name, body, promise):
    """(verdict, detail)"""
    import z3
    names = slots_of(body)
    numbers = to_numbers(promise, names)
    values = [z3.BitVec(n, 32) for n in names]
    says = run(steps(numbers), values) == 1

    def solve(claim):
        solver = z3.Solver()
        solver.set("timeout", 20000)
        solver.add(claim)
        return solver.check(), solver
    # A promise that no answer could break is worth nothing.
    if solve(z3.Not(says))[0] == z3.unsat:
        return "SAYS NOTHING", "no answer could break it"
    code = re.sub(r"//.*", "", body)
    code = re.sub(r"^\s*->.*\n", "", code)
    code = re.sub(r"^\s*param \w+", "", code, flags=re.M)
    try:
        gives = run(steps(to_numbers(code, names[:-1])), values[:-1])
    except Refused as why:
        return "NOT TRIED", str(why)
    found, solver = solve(z3.Not(z3.substitute(says, (values[-1], gives))))
    if found == z3.unsat:
        return "PROVED", "for every input"
    if found != z3.sat:
        return "NOT SETTLED", "the solver gave up"
    model = solver.model()
    case = [f"{n} = {model.eval(v, True).as_signed_long()}" for n, v in zip(names, values[:-1])]
    return "BROKEN", ", ".join(case) + f" gives {model.eval(gives, True).as_signed_long()}"


def verdicts(text):
    for match in FUNCTION.finditer(text):
        for promise in PROMISE.finditer(match[2]):
            try:
                yield (match[1], *prove(match[1], match[2], promise[2]))
            except Refused as why:
                yield match[1], "REFUSED", str(why)


def main():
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
    sys.exit(0 if results and all(v == "PROVED" for _, v, _ in results) else 1)


if __name__ == "__main__":
    main()
