#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Stands in for `rattle` when the harness is tested, by wrapping rustc.

fake_rattle.py [--refuse REGEX] [--accept REGEX] [--plant OLD=>NEW] [--crash REGEX] build ..

It refuses each line that matches --refuse. If rustc refuses one that matches --accept, it drops that
line and goes on, so that only it accepts the line. It compiles each OLD as NEW, which is a miscompilation. If any line matches
--crash, it dies. It says nothing of the real compiler, except for the form of a command and an error.
"""

import argparse
import json
import os
import re
import signal
import subprocess
import sys
import tempfile

import compilers
import programs


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--refuse")
    parser.add_argument("--accept")
    parser.add_argument("--crash")
    parser.add_argument("--plant", action="append", default=[])
    parser.add_argument("step", choices=["build"])
    parser.add_argument("--unproved", action="store_true", required=True)
    parser.add_argument("--crate-name", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--library-crates", required=True)
    parser.add_argument("crates", nargs="+")
    options = parser.parse_args()

    # Each is NAME=ROOT[,DEPENDENCY]..., and a library that is already built has an .rti for its root.
    roots = {}
    for crate in options.crates:
        name, _, rest = crate.partition("=")
        root, *dependencies = rest.split(",")
        if not root.endswith(".rti"):
            roots[name] = (root, dependencies)

    dropped = set()
    while True:
        errors = build(roots, options, dropped)
        allowed = {(path, line) for path, line, message, text in errors if options.accept and re.search(options.accept, text)}
        if not allowed - dropped:
            break
        dropped |= allowed
    if errors:
        return refuse(errors)
    with open(options.output, "w") as file:
        file.write(WRAPPER)
    os.chmod(options.output, 0o755)
    return 0


def build(roots, options, dropped):
    """Builds the crates, and gives each error as (path, line, message, the line's text)."""
    errors = []
    texts = {}
    with tempfile.TemporaryDirectory() as folder:
        is_plain = os.path.exists("base.rt")
        for path in [root for root, _ in roots.values()] + (["base.rt"] if is_plain else []):
            with open(path) as file:
                texts[path] = file.read().split("\n")
            text = "\n".join("" if (path, i) in dropped else line for i, line in enumerate(texts[path], 1))
            with open(os.path.join(folder, path.replace(".rt", ".rs")), "w") as file:
                file.write(translate(path, text, is_plain, options, errors))
        if errors:
            return errors

        for name, (root, dependencies) in roots.items():
            is_program = name == options.crate_name
            words = ["rustc", *compilers.Rustc.FLAGS, f"-L{folder}", f"--crate-name={name}", root.replace(".rt", ".rs")]
            words += [f"--crate-type={'bin' if is_program else 'rlib'}"]
            words += [f"--extern={it}={folder}/lib{it}.rlib" for it in dependencies if it in roots]
            if is_program:
                words += ["-o", os.path.abspath(options.output) + ".real"]
            result = subprocess.run(words, cwd=folder, capture_output=True, text=True)
            if result.returncode:
                for path, line, message in compilers._rustc_errors(result.stderr):
                    path = path.replace(".rs", ".rt")
                    if path in texts:
                        errors.append((path, line, message, texts[path][line - 1]))
                if not errors:
                    sys.exit(result.stderr)
                return errors
    return []


# Rattle's programs panic by SIGILL, and rustc's by SIGABRT.
WRAPPER = """#!/bin/sh
"$0.real" "$@"
status=$?
[ $status != 134 ] || kill -ILL $$
exit $status
"""


def translate(path, text, is_plain, options, errors):
    if path == "base.rt":
        return programs.spell_base(text)
    if path == "support.rt":
        return programs.spell_support(text)

    lines = []
    for number, line in enumerate(text.split("\n"), 1):
        # `named` has a spelling of its own. A program of that topic is the one that has named impls.
        topic = None if is_plain else "named"
        line = programs.spell_twin(line, topic).replace("fn rattle_main() -> u8", "fn main() -> u8")
        if line.startswith("#![dialect(Rust)]"):
            line = ""
        if options.crash and re.search(options.crash, line):
            os.kill(os.getpid(), signal.SIGILL)
        if options.refuse and re.search(options.refuse, line):
            errors.append((path, number, "the fake compiler refuses this", line))
        for plant in options.plant:
            old, _, new = plant.partition("=>")
            line = line.replace(old, new)
        if line.startswith("fn main() -> u8"):
            line = "fn main() -> std::process::ExitCode { std::process::ExitCode::from(rattle_main()) } " + line.replace(
                "main", "rattle_main"
            )
        lines.append(line)
    return "\n".join(lines)


def refuse(errors):
    """Prints errors as `compiler/cli/src/render.rt` does, but for the excerpts."""
    for path, line, message, _ in errors:
        print(f"error: {json.dumps(message)[1:-1]}\n --> {path}:{line}:1\n  |\n", file=sys.stderr)
    print(f"found {len(errors)} errors", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
