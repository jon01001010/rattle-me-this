# SPDX-License-Identifier: Apache-2.0

"""How a run ended, and the documented ways in which Rattle's runs differ from rustc's.

Each rule below is a guess that a mismatch has a documented cause, and it can hide a bug that looks alike.
So a rule sees only a program that was already shrunk, it is as narrow as its document allows, and
`compare.py` counts what each one hides. Before you add one, find the sentence that documents it.
Most of the dialect's gotchas about which method a call picks have no rule, since no pattern tells
them from a miscompilation. Read those mismatches by hand, beside tests/dialect/README.md.
"""

import re
import signal
from dataclasses import dataclass
from typing import Callable

OVERFLOWED = b"has overflowed its stack"

# Endings that say nothing about what the program means.
RESOURCE_ENDINGS = ("a stack overflow", "the limit of time", "the limit of memory", "the limit of output")


def ending(outcome, compiler):
    """Names how a run ended, alike for both compilers."""
    if outcome.limit:
        return f"the limit of {outcome.limit}"
    status = outcome.status
    if status >= 0:
        return f"status {status}"
    # A Rattle program panics by SIGILL, and dies by SIGTRAP if its stack overflows ("A panic aborts" in
    # docs/REFERENCE.md). One of rustc's dies by SIGABRT either way, given `-Cpanic=abort`.
    if compiler == "rattle":
        names = {signal.SIGILL: "a panic", signal.SIGTRAP: "a stack overflow"}
    else:
        names = {signal.SIGABRT: "a stack overflow" if OVERFLOWED in outcome.errors else "a panic"}
    return names.get(-status, f"signal {-status}")


def record(outcome, compiler):
    """What two runs are compared by."""
    how = ending(outcome, compiler)
    output = outcome.output
    if how == "a panic":
        # "Any other abort, such as a bad index's, .. loses an unfinished line" (library/std/README.md, "IO").
        output = output[: output.rfind(b"\n") + 1]
    return how, output


@dataclass(frozen=True)
class Rule:
    name: str
    # Where the difference is documented.
    source: str
    # Takes the shrunk program's text, and what each compiler's program printed.
    explains: Callable[[str, str, str], bool]


def _lines_match(left, right, change):
    return [change(it) for it in left.split("\n")] == [change(it) for it in right.split("\n")]


def _same_events(left, right):
    """The same lines, in another order."""
    return sorted(left.split("\n")) == sorted(right.split("\n"))


def _derives(text, *names):
    """Whether one item derives all of these. Several attributes in a row count as one."""
    for item in re.findall(r"(?:#\[derive\([^)]*\)\]\s*)+", text):
        if all(re.search(rf"\b{name}\b", item) for name in names):
            return True
    return False


def _differing(left, right):
    """The lines that only one side has."""
    return set(left.split("\n")) ^ set(right.split("\n"))


def _without_comparisons(text):
    return [line for line in text.split("\n") if not re.match(r"(eq|cmp|partial_cmp) #|call \d", line)]


DIALECT = "tests/dialect/README.md"
STD = "library/std/README.md"
CORE = "library/core/README.md"
THREATS = "docs/THREAT_MODEL_DETAILS.md"

RULES = [
    Rule(
        "derived partial_cmp calls cmp",
        f"{DIALECT}, Comparisons",
        lambda text, a, b: _derives(text, "PartialOrd", "Ord")
        and _lines_match(a, b, lambda line: line.replace("partial_cmp ", "cmp ")),
    ),
    Rule(
        "derived clone copies",
        f"{DIALECT}, Limits; {THREATS}, Known bugs in the front end",
        lambda text, a, b: _derives(text, "Copy", "Clone") and bool(re.search(r"impl\b[^{]*\bClone for", text)),
    ),
    Rule(
        "function pointers compare unequal",
        f"{DIALECT}, Comparisons; {THREATS}, Known bugs in the front end",
        lambda text, a, b: bool(re.search(r"\bfn ?\([^)]*\)|fn_addr_eq", text))
        and "==" in text
        and _lines_match(a, b, lambda line: re.sub(r"\b(true|false)\b", "?", line)),
    ),
    Rule(
        "a Discriminant prints as an i64",
        f"{DIALECT}, Comparisons",
        lambda text, a, b: "discriminant(" in text,
    ),
    Rule(
        "a hash table's order",
        f"{DIALECT}, Comparisons; each has a hasher of its own",
        lambda text, a, b: bool(re.search(r"Hash(Map|Set)|DefaultHasher", text)) and sorted(a) == sorted(b),
    ),
    Rule(
        "number, order and sides of comparisons",
        f"{CORE}, on what sorting, the maps and the heap promise",
        lambda text, a, b: bool(re.search(r"sort|BTree|BinaryHeap|\b(min|max)\w*\(|select_nth|strip_prefix|trim_", text))
        and _without_comparisons(a) == _without_comparisons(b),
    ),
    Rule(
        "when an adapter drops its parts",
        f"{CORE}, on what adapters drop in no promised order",
        lambda text, a, b: bool(re.search(r"iter\w*\(|\.(map|filter|zip|chain|take|skip|collect|drain)\w*\(", text))
        and _same_events(a, b),
    ),
    Rule(
        "what is left of an array drops from first to last",
        f"{DIALECT}, Limits; {THREATS}, Known bugs in the front end",
        lambda text, a, b: bool(re.search(r"\[[^\]]*\]\s*(=|=>|if)\s", text)) and _same_events(a, b),
    ),
    Rule(
        "zip takes an extra item",
        f"{CORE}, on `zip`",
        lambda text, a, b: "zip(" in text,
    ),
    Rule(
        "repeat_n clones items that it passes",
        f"{CORE}, on `repeat_n`",
        lambda text, a, b: "repeat_n" in text,
    ),
    Rule(
        "a Display impl is gathered before the writer sees it",
        f"{DIALECT}, Limits; {STD}, Formatting and text",
        lambda text, a, b: bool(re.search(r"impl\b[^{]*\b(Display|Debug|Write) for", text)) and _same_events(a, b),
    ),
    Rule(
        "Debug of iterators, PhantomData, Fuse and ranges",
        f"{STD}, Formatting and text",
        lambda text, a, b: bool(re.search(r"\{[^}]*\?\}", text))
        and bool(re.search(r"PhantomData|DefaultHasher|RawWaker|iter\w*\(|rsplit|flat_map|\.fuse\(|flatten|zip|\.\.=", text))
        and all(re.search(r"Iter|Fuse|Flatten|Rev|Zip|Phantom|exhausted|Drain|Raw|Hasher", it) for it in _differing(a, b)),
    ),
    Rule(
        "the text of Linux's errors",
        f"{STD}, IO, files and the process",
        lambda text, a, b: bool(re.search(r"io::|Error", text))
        and all("os error" in it or "Os {" in it for it in _differing(a, b)),
    ),
    Rule(
        "type_name has its own text",
        f"{DIALECT}, Limits",
        lambda text, a, b: "type_name" in text,
    ),
    Rule(
        "type_id of a reference to something with no size",
        f"{DIALECT}, Gotchas in lookup",
        lambda text, a, b: "type_id" in text or "TypeId" in text,
    ),
    Rule(
        "a char has no spare values, so an Option of it is larger",
        f"{DIALECT}, Limits",
        lambda text, a, b: bool(re.search(r"(size|align)_of", text)) and bool(re.search(r"char|Duration|Instant|Layout", text)),
    ),
    Rule(
        "two Wakers are never the same",
        f"{STD}, Allocation and pointers",
        lambda text, a, b: "will_wake" in text,
    ),
    Rule(
        "a panic aborts, so nothing catches one",
        f"{STD}, Formatting and text",
        lambda text, a, b: "catch_unwind" in text,
    ),
]


def documented(text, rattle, rustc):
    """The first rule that explains why these outcomes differ, or `None`."""
    left, right = (it.output.decode(errors="replace") for it in (rattle, rustc))
    if left == right:
        # Only the endings differ, which no rule explains.
        return None
    return next((rule for rule in RULES if rule.explains(text, left, right)), None)
