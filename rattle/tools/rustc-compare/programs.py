# SPDX-License-Identifier: Apache-2.0

"""A random program's lines, the crates that they lie in, and their spelling for rustc.

Line N of a program is line N + PROLOGUE of its crate's file, for either compiler, so an error's place
names a line of the program. A line of the other crate, or one that was removed, is blank there.
"""

import re
from dataclasses import dataclass, replace

# How many lines a file has before the program's.
PROLOGUE = 4

APP, LIBRARY = "app", "library"


@dataclass(frozen=True)
class Home:
    """The crate of a line and, in a topic's program, the case that it belongs to."""

    crate: str
    case: int | None = None


@dataclass(frozen=True)
class Program:
    seed: int
    # The program is a topic's cases, or else one program of two crates.
    topic: str | None
    lines: tuple[str, ...]
    homes: tuple[Home, ...]

    @property
    def name(self):
        return f"{self.topic or 'pair'}-{self.seed}"

    def live(self):
        return [index for index, line in enumerate(self.lines) if line.strip()]

    def without(self, indices):
        gone = set(indices)
        return replace(self, lines=tuple("" if i in gone else line for i, line in enumerate(self.lines)))

    def cases(self):
        """The cases that still have something to run. A program of two crates is one case, `None`."""
        if self.topic is None:
            return [None]
        text = "\n".join(self.lines)
        return [int(number) for number in re.findall(r"^mod case(\d+) \{.*\bpub fn run\(\)", text, re.M)]

    def only(self, case):
        """The program with that case alone."""
        if case is None:
            return self
        return self.without(i for i, home in enumerate(self.homes) if home.case != case)

    def text(self):
        return "\n".join(line for line in self.lines if line.strip()) + "\n"

    def sources(self, twin):
        """The files' names and texts, but for `base` or `support`, which are the same for every program."""
        ending = "rs" if twin else "rt"
        files = {}
        for crate in (LIBRARY, APP):
            before, after = self._frame(crate, twin)
            body = [
                (spell_twin(line, self.topic) if twin else line) if home.crate == crate else ""
                for line, home in zip(self.lines, self.homes)
            ]
            before = before + [""] * (PROLOGUE - len(before))
            files[f"{crate}.{ending}"] = "\n".join(before + body + after) + "\n"
        return files

    def _frame(self, crate, twin):
        """What comes before and after a crate's lines."""
        if self.topic is None:
            if crate == APP and twin:
                return [], [
                    "fn main() -> ::std::process::ExitCode { ::std::process::ExitCode::from(rattle_main()) }"
                ]
            return [], []

        before = [] if twin else ["#![dialect(Rust)]"]
        if crate == LIBRARY:
            return before, []
        arms = "".join(f"{case} => case{case}::run(), " for case in self.cases())
        main = f'fn main() {{ match support::start() {{ {arms}_ => panic!("no such case") }} support::finish(); }}'
        return before + ["use library::*;"], [main]


def parse(text, seed, topic):
    """Splits what `random_program` printed."""
    lines = tuple(text.rstrip("\n").split("\n"))
    homes = []
    if topic is None:
        # The library comes first, and the app begins by importing it.
        crate = LIBRARY
        for line in lines:
            if line.startswith("use library::{a, base};"):
                crate = APP
            homes.append(Home(crate))
        if crate != APP:
            raise ValueError("the program has no line that imports its library")
    else:
        home = Home(APP)
        for line in lines:
            if start := re.match(r"(pub )?mod (part|case)(\d+) \{", line):
                public, kind, number = start.groups()
                home = Home(LIBRARY if public and kind == "part" else APP, int(number))
            homes.append(home)
    return Program(seed, topic, lines, tuple(homes))


# Spelling a line for rustc.


def spell_twin(line, topic):
    code, comment, twin = line.partition("// twin:")
    if comment:
        return twin.strip()
    if topic is None:
        return spell_plain(line)
    if topic == "named":
        return spell_named(line)
    return line


def spell_plain(line):
    """Plain Rattle writes `Drop` where Rust implies it, and its `main` may return a `u8`."""
    line = re.sub(r"#\[derive\(([^)]*)\)\]", _without_drop, line)
    # Without this a method can't take `self`.
    line = re.sub(r"\bSelf: Drop\b", "Self: Sized", line)
    line = re.sub(r"\s*\+\s*Drop\b", "", line)
    # `T: Drop` leaves `T:`, which is a bound that says nothing.
    line = re.sub(r"(?<!:):\s*Drop\b(\s*\+)?", ": ", line)
    return line.replace("fn main() -> u8", "fn rattle_main() -> u8")


def _without_drop(derive):
    names = [name.strip() for name in derive[1].split(",")]
    names = [name for name in names if name and name != "Drop"]
    return f"#[derive({', '.join(names)})]" if names else ""


def spell_named(line):
    """A named impl for `P` becomes one for the wrapper of that name, which another line's twin declares."""
    line = re.sub(r"#\[keyed_by\(\w+\)\]", "", line)

    def rename(header):
        parameters, trait, subject, name = header.groups()
        is_generic = re.match(rf"<{subject}\b", parameters or "")
        return f"impl{parameters or ''} {trait} for {name}{f'<{subject}>' if is_generic else ''} {{"

    return re.sub(r"\bpub impl(<\w+: \w+>)? ([^{}]*?) for (\w+) as (\w+) \{", rename, line)


# What differs in `sample/base.rt` besides `Drop`, which the generator's programs never write.
BASE_TWINS = [
    ("std::io::write(1, &line)", "std::io::Write::write_all(&mut std::io::stdout(), &line)"),
    ("fn poll(&pin mut self, ", "fn poll(mut self: core::pin::Pin<&mut Self>, "),
    ("    fn finish(pin self) {}\n", ""),
    ("(mut polls: u32, mut future: F)", "(mut polls: u32, future: F)"),
    ("    let mut context =", "    let mut future = core::pin::pin!(future);\n    let mut context ="),
    ("F::poll(&pin mut future, ", "F::poll(future.as_mut(), "),
]


def spell_base(text):
    for old, new in BASE_TWINS:
        if text.count(old) != 1:
            raise ValueError(f"base.rt has changed: it should have one `{old.strip()}`")
        text = text.replace(old, new)
    return "\n".join(spell_plain(line) for line in text.split("\n"))


def spell_support(text):
    return text.replace("#![dialect(Rust)]", "", 1)


# Which lines can go without unbalancing the rest.


def _brackets(text):
    """Each line's net count of open brackets, and the lowest that the count gets within it."""
    counts = [[0, 0]]
    comments = 0
    position = 0
    while position < len(text):
        rest = text[position : position + 2]
        if text[position] == "\n":
            counts.append([0, 0])
        elif comments or rest == "/*":
            if rest in ("/*", "*/"):
                comments += 1 if rest == "/*" else -1
                position += 1
        elif rest == "//":
            end = text.find("\n", position)
            position = (len(text) if end < 0 else end) - 1
        elif literal := _LITERAL.match(text, position):
            for _ in range(literal[0].count("\n")):
                counts.append([0, 0])
            position = literal.end() - 1
        elif text[position] in "([{":
            counts[-1][0] += 1
        elif text[position] in ")]}":
            counts[-1][0] -= 1
            counts[-1][1] = min(counts[-1])
        position += 1
    return counts


# A raw string, a string, or a character that isn't a lifetime.
_LITERAL = re.compile(
    r"""(?<![A-Za-z0-9_])[bc]?r(?P<hashes>\#*)".*?"(?P=hashes) | "(?:\\.|[^"\\])*" | '(?:\\[^\n]+?|[^'\\\n])'""",
    re.S | re.X,
)


def blocks(program):
    """The smallest run of lines from each live line that leaves the brackets balanced, as (first, last)."""
    counts = _brackets("\n".join(program.lines))
    found = []
    for first in program.live():
        net, low = counts[first]
        if low < 0:
            continue
        last = first
        while net > 0 and last + 1 < len(counts):
            last += 1
            if net + counts[last][1] < 0:
                break
            net += counts[last][0]
        if net == 0:
            found.append((first, last))
    return found


def block_of(found, index):
    """The smallest of these blocks that has this line, if any does."""
    around = [it for it in found if it[0] <= index <= it[1]]
    return min(around, key=lambda it: it[1] - it[0], default=None)
