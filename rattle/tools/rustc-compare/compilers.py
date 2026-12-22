# SPDX-License-Identifier: Apache-2.0

"""Building a program with either compiler, and finding the lines that it refuses."""

import json
import os
import re
from dataclasses import dataclass, field

import programs
import sandbox

LIBRARY_CRATES = ["core", "os", "access", "heap", "global", "alloc", "std"]


@dataclass
class Build:
    is_accepted: bool
    # The lines of the program that have an error of their own, each with its first message.
    refused: dict[int, str] = field(default_factory=dict)
    # All that the compiler said, or what it died of.
    report: str = ""
    # The compiler crashed, reached a limit, or gave no reason that names a line of the program.
    is_broken: bool = False
    executable: str | None = None


def _judge(outcome, errors):
    """Reads a compiler's exit status, given the errors that it printed as (path, line, message)."""
    report = outcome.errors.decode(errors="replace")
    if outcome.limit:
        return Build(False, report=f"the compiler reached its limit of {outcome.limit}\n{report}", is_broken=True)
    if outcome.status == 0:
        return Build(True, report=report)
    if outcome.status < 0:
        return Build(False, report=f"the compiler died of signal {-outcome.status}\n{report}", is_broken=True)

    refused = {}
    for path, line, message in errors:
        crate = os.path.splitext(os.path.basename(path))[0]
        if crate in (programs.APP, programs.LIBRARY) and line > programs.PROLOGUE:
            refused.setdefault(line - programs.PROLOGUE - 1, message)
    return Build(False, refused, report, is_broken=not refused)


def _write(folder, files):
    os.makedirs(folder, exist_ok=True)
    for name, text in files.items():
        with open(os.path.join(folder, name), "w") as file:
            file.write(text)


class Rattle:
    """`rattle build --unproved`, as the README of the tree gives it."""

    name = "rattle"

    def __init__(self, command, library, tests, limits, dependencies, flags=()):
        self.command = command
        self.library = library
        self.limits = limits
        self.dependencies = dependencies
        self.flags = list(flags)
        self.support = _read(tests, "support.rt")
        self.base = _read(tests, "sample/base.rt")

    def sources(self, program):
        fixed = {"base.rt": self.base} if program.topic is None else {"support.rt": self.support}
        return fixed | program.sources(twin=False)

    def arguments(self, program):
        """The paths of the sources are relative, since an error repeats them."""
        below = list(self.dependencies)
        crates = []
        for crate in ([] if program.topic is None else ["support"]) + [programs.LIBRARY, programs.APP]:
            crates.append(f"{crate}={crate}.rt," + ",".join(below))
            below.append(crate)
        interfaces = [f"{it}={os.path.join(self.library, it, it)}.rti" for it in LIBRARY_CRATES]
        return [
            *self.command, "build", "--unproved", *self.flags, "--crate-name", programs.APP, "--output", "app",
            "--library-crates", ",".join(LIBRARY_CRATES), *interfaces, *crates,
        ]

    def build(self, program, folder):
        _write(folder, self.sources(program))
        outcome = sandbox.run(self.arguments(program), folder, self.limits, folder, compiler_environment())
        build = _judge(outcome, _rattle_errors(outcome.errors.decode(errors="replace")))
        build.executable = os.path.join(folder, "app")
        return build


def _rattle_errors(report):
    """An error is `error: MESSAGE` and then ` --> PATH:LINE:COLUMN`, as `compiler/cli/src/render.rt` has it."""
    message = ""
    for line in report.split("\n"):
        if line.startswith("error: "):
            message = line.removeprefix("error: ")
        elif place := re.fullmatch(r" *--> (.+):(\d+):(\d+)", line):
            yield place[1], int(place[2]), message


class Rustc:
    name = "rustc"

    # Rattle's dialect aborts on a panic and checks each operation, and it has no lints.
    FLAGS = [
        "--edition=2024", "--cap-lints=allow", "--error-format=json",
        "-Cpanic=abort", "-Coverflow-checks=on", "-Cdebug-assertions=on", "-Ccodegen-units=4",
    ]

    def __init__(self, command, tests, limits, folder, flags=()):
        self.command = command
        self.limits = limits
        self.flags = list(flags)
        self.base = programs.spell_base(_read(tests, "sample/base.rt"))
        self.support = programs.spell_support(_read(tests, "support.rt"))
        self.folder = folder
        _write(folder, {"support.rs": self.support})
        outcome = self._run(folder, "support", "rlib", [], "link")
        if outcome.status != 0:
            raise RuntimeError(f"rustc can't build support.rs:\n{outcome.errors.decode()}")

    def sources(self, program):
        fixed = {"base.rs": self.base} if program.topic is None else {"support.rs": self.support}
        return fixed | program.sources(twin=True)

    def arguments(self, crate, kind, dependencies, emit):
        externs = [f"--extern={name}={path}" for name, path in dependencies]
        return [
            *self.command, *self.FLAGS, *self.flags, f"--crate-name={crate}", f"--crate-type={kind}",
            f"--emit={emit}", f"-L{self.folder}", *externs, f"{crate}.rs",
        ]

    def _run(self, folder, *arguments):
        return sandbox.run(self.arguments(*arguments), folder, self.limits, folder, compiler_environment())

    def build(self, program, folder):
        _write(folder, self.sources(program))
        support = [] if program.topic is None else [("support", os.path.join(self.folder, "libsupport.rlib"))]
        # The quick steps find nearly all errors, and the others find those of constants in generic code.
        for emit, file in (("metadata", "liblibrary.rmeta"), ("link", "liblibrary.rlib")):
            for crate, kind, dependencies in (
                (programs.LIBRARY, "rlib", support),
                (programs.APP, "bin", support + [("library", os.path.join(folder, file))]),
            ):
                outcome = self._run(folder, crate, kind, dependencies, emit)
                build = _judge(outcome, _rustc_errors(outcome.errors.decode(errors="replace")))
                if not build.is_accepted:
                    build.report = _rendered(build.report)
                    return build
        return Build(True, executable=os.path.join(folder, "app"))


def _diagnostics(report):
    for line in report.split("\n"):
        if line.startswith("{"):
            yield json.loads(line)


def _rustc_errors(report):
    for diagnostic in _diagnostics(report):
        if diagnostic.get("level", "").startswith("error"):
            for span in diagnostic["spans"]:
                if span["is_primary"]:
                    # A macro of `support.rs` may have written the code, so also give the place of each call.
                    while span:
                        yield span["file_name"], span["line_start"], diagnostic["message"]
                        span = (span.get("expansion") or {}).get("span")


def _rendered(report):
    plain = [line for line in report.split("\n") if not line.startswith("{")]
    return "".join(it.get("rendered") or "" for it in _diagnostics(report)) + "\n".join(plain)


def compiler_environment():
    """What rustup needs. A program could otherwise read the rest with `env!`."""
    kept = ("PATH", "HOME", "RUSTUP_HOME", "CARGO_HOME", "RUSTUP_TOOLCHAIN", "TMPDIR")
    return {name: os.environ[name] for name in kept if name in os.environ}


def _read(folder, name):
    with open(os.path.join(folder, name)) as file:
        return file.read()
