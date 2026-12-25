#!/usr/bin/env python3
"""Compiles roots to ARM64: compile.py OUT ROOT... [-- NAME=ROOT.rt[,DEPENDENCY...]...]

OUT gets image.S (the code and constants, as numbers), direct.h (for C: the types and a function for each root) and, for reading only,
symbols. A root is a function's path, or a crate or module, for all its functions without generic arguments. The crates after
`--` come after the kernel's nine, as in ../arm/mir.sh.

What makes the code is src/, which antt evaluates. This script tells it what to evaluate and writes down what comes out. It is trusted
for the second: that image.S has each item's bytes at its offset, that each name goes with its root, and for the header (header.py).
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

here = os.path.dirname(os.path.abspath(__file__))
kernel = os.path.dirname(here)
rattle = os.path.join(os.path.dirname(kernel), "rattle")
sys.dont_write_bytecode = True
sys.path[:0] = [here, os.path.join(kernel, "arm")]
import header  # noqa: E402

ANTT = os.environ.get("ANTT", rattle + "/build/cargo/release/antt")
JOBS = int(os.environ.get("JOBS", "4"))
COMPILER = os.path.abspath(os.environ.get("ARM64_COMPILER", here))      # test.sh names a changed copy, to plant a fault
LIBRARY = "core,os,access,heap,global,alloc,std"
NINE = ["gate=gate/src/lib.rt,core", "clamp=clamp/src/lib.rt,core", "registry=registry/src/lib.rt,core,gate,clamp",
        "memory=memory/src/lib.rt,core", "bridge=bridge/src/lib.rt,core,memory", "words=words/src/lib.rt,core",
        "steps=steps/src/lib.rt,core,memory,words", "machine=machine/src/lib.rt,core,memory,words,steps",
        "route=route/src/lib.rt,core,gate,clamp,registry"]
USES = """use Arm64.Survey
use Arm64.Program
use RattleMini.Item
use RattleMini.Linker.Directory
use RattleLanguage.Syntax
use RattleLanguage.Types
use RattleLanguage.Value
use RattleIeee.Float
use std.Bool
from std.Option use Option, none, some
from Prim.Native.Nat use ℕ
from std.List use List, [], ◌∷◌
from Build.Whole use value as Whole
"""


def stop(message):
    sys.exit("compile.py: " + message)


def run(command, **more):
    done = subprocess.run(command, **more)
    if done.returncode != 0:
        stop("%s failed%s" % (command[0], ": " + done.stderr.decode() if done.stderr else ""))
    return done.stdout


# ---- What antt prints

def parts(text, separator):
    """Splits at a separator that is in no bracket."""
    out, depth, start = [], 0, 0
    for found in re.finditer(r"[({\[]|[)}\]]|" + re.escape(separator), text):
        if found[0] == separator:
            if depth == 0:
                out.append(text[start:found.start()].strip())
                start = found.end()
        else:
            depth += 1 if found[0] in "({[" else -1
    return out + [text[start:].strip()]


def bare(text):
    text = text.strip()
    while text.startswith("(") and len(parts(text[1:-1], ")")) == 1:
        text = text[1:-1].strip()
    return text


def elements(text):
    out = parts(bare(text), "∷")
    if out.pop() != "[]":
        stop("antt printed what is no list: " + text[:200])
    return out


def fields(text):
    text = bare(text)
    if not text.startswith("record {"):
        stop("antt printed what is no record: " + text[:200])
    return dict((name.strip(), value) for name, value in (f.split("=", 1) for f in parts(text[len("record {"):-1], ";")))


def numbers(text):
    return [int(n) for n in elements(text)]


class Build:
    """A project folder for antt, whose module Whole has the program."""

    def __init__(self, folder):
        self.folder = folder
        self.made = 0
        os.makedirs(folder + "/src", exist_ok=True)
        os.makedirs(folder + "/cache", exist_ok=True)
        self.env = dict(os.environ, ANTT_CACHE_DIR=os.environ.get("ANTT_CACHE_DIR", folder + "/cache"))
        mounts = {}
        for project in COMPILER, rattle + "/bootstrap/backend", rattle + "/logic/generated":
            for name, path in re.findall(r'"([^"]*)": "([./][^"]*)"', open(project + "/antt-project.json").read()):
                mounts[name] = os.path.realpath(os.path.join(project, path))
        mounts["RattleGenerated"] = os.path.realpath(rattle + "/logic/generated")
        mounts["Arm64"] = COMPILER
        self.project(folder, "Build", "src", mounts)

    def project(self, folder, name, src, mounts):
        with open(folder + "/antt-project.json", "w") as out:
            out.write('{"name": "%s", "src": "%s", "mounts": {%s}, "native-extensions": ["nat", "char", "string"]}\n'
                      % (name, src, ", ".join('"%s": "%s"' % it for it in sorted(mounts.items()) if it[0] != name)))

    def define(self, name, text):
        with open("%s/src/%s.antt" % (self.folder, name), "w") as out:
            out.write(text)
        with open(self.folder + "/src/Lib.antt", "a") as out:
            out.write("pub mod %s\n" % name)

    def evaluate(self, terms, more=""):
        """The values of terms, each a pair of a type and a term."""
        def one(name):
            done = subprocess.run([ANTT, "nf", "--whole", "--step-limit", "400000000000", "--memory-limit", "12GiB",
                                   "src/%s.antt" % name, "value"], cwd=self.folder, env=self.env, capture_output=True)
            if done.returncode != 0 or not done.stdout.strip():
                why = subprocess.run([ANTT, "check", "src/%s.antt" % name], cwd=self.folder, env=self.env, capture_output=True)
                text = "\n".join(l for l in (why.stdout + why.stderr).decode().split("\n") if "warning:" not in l)
                stop("antt has no value for %s/src/%s.antt:\n%s\n%s" % (self.folder, name, done.stderr.decode()[-1000:], text[:3000]))
            return done.stdout.decode().strip()
        names = []
        for kind, term in terms:
            self.made += 1
            names.append("Step%d" % self.made)
            self.define(names[-1], USES + more + "\nabbrev pub value : %s\nvalue = %s\n" % (kind, term))
        with ThreadPoolExecutor(JOBS) as pool:
            return list(pool.map(one, names))


def batches(items, least):
    size = max(least, (len(items) + JOBS - 1) // JOBS)
    return [items[i:i + size] for i in range(0, len(items), size)]


def listed(terms):
    return "(%s)" % " ∷ ".join(terms + ["[]"])


# ---- The program, as antt modules

def listing_tool(out):
    """compiler/cli/listing, which Rattle has for its own recheck. LISTING says where it is, or where to put it."""
    tool = os.path.abspath(os.environ.get("LISTING", out + "/listing"))
    if not os.path.exists(tool):
        folder = os.path.dirname(tool) + "/listing.build"
        os.makedirs(folder, exist_ok=True)
        script = """set -euo pipefail; cd "$1"; bash bootstrap/recheck/without-antt.sh "$2/without-antt" > /dev/null; source bootstrap/steps.sh
            for c in $(crates compiler/cli/listing); do echo "$(name $c)=$PWD/$(root $c)$(for d in $(dependencies $c); do printf ,%s $(name $d); done)"; done |
                sed "s|$PWD/compiler/antt/src/|$2/without-antt/|" > "$2/listing.crates"
            build/rattle build --unproved --crate-name listing --output "$3" --library-crates """ + LIBRARY + """ $(cat "$2/listing.crates")"""
        run(["bash", "-c", script, "listing", os.path.realpath(rattle), folder, tool], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    return tool


def program(out, roots, extra):
    """Writes the modules of all that the roots reach, and returns the items' names and the roots."""
    top = os.path.realpath(os.path.join(kernel, ".."))
    named = [("core", rattle + "/library/core/src/lib.rt", [])]
    for spec in NINE:
        name, rest = spec.split("=")
        path, *below = rest.split(",")
        named.append((name, kernel + "/" + path, below))
    for spec in extra:
        name, rest = spec.split("=")
        path, *below = rest.split(",")
        named.append((name, path, ["core"] + below))
    run(["bash", kernel + "/arm/mir.sh", out + "/mir"] + extra, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    run([sys.executable, here + "/reach.py", out + "/crates", out + "/names"] + roots + ["--"]
        + ["%s/mir/%s.mir" % (out, name) for name, _, _ in named], stderr=subprocess.PIPE)
    # One file has the MIR of all crates. The tool reads their sources from an archive.
    tool, files, specs = listing_tool(out), [], []
    for name, path, below in named:
        path = os.path.relpath(os.path.realpath(path), top)
        folder = os.path.dirname(path)
        specs.append(",".join(["%s=%s" % (name, path)] + below))
        files += sorted(os.path.join(d, f) for d, _, found in os.walk(os.path.join(top, folder)) for f in found if f.endswith(".rt"))
    files = sorted(set(os.path.relpath(f, top) for f in files))
    archive = run(["tar", "c", "--format=ustar", "--dereference", "--hard-dereference"] + files, cwd=top, stdout=subprocess.PIPE)
    whole = run([tool, "mir", "--library-crates", LIBRARY] + specs, input=archive, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    terms = run([tool, "terms", out + "/crates"], input=whole, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    build = Build(out + "/build")
    with open(build.folder + "/src/Lib.antt", "w") as lib:
        lib.write("pub mod Crates\npub mod Indices\npub mod Whole\n")
    quoted = re.findall(rb'^"(Quoted-[0-9]+\.code)', terms, re.M)
    code = list(dict.fromkeys(quoted))
    run(["awk", "-v", b"crates=" + b" ".join(code), "-v", "terms=RattleGenerated.Terms", "-f", rattle + "/bootstrap/recheck/quote.awk"],
        input=terms, cwd=build.folder, stderr=subprocess.PIPE)
    depth = re.search(r"^pub const DEFAULT_TYPE_DEPTH: u32 = (\d+);", open(rattle + "/compiler/limits/src/lib.rt").read(), re.M)[1]
    with open(build.folder + "/src/Whole.antt", "w") as text:
        text.write("""from Build.Indices use value as indices
from RattleLanguage.Limits use CompilationConfig
from RattleMini.Index use source_of
from RattleMini.Source use Source

abbrev pub limits : CompilationConfig
limits = record { max_type_depth = %s }

abbrev pub value : Source
value = source_of limits indices 0
""" % depth)
    names, wanted = {}, []
    for line in open(out + "/names"):
        kind, number, name = line.rstrip("\n").split(" ", 2)
        names[int(number)] = name
        if kind == "root":
            wanted.append((int(number), name))
    return build, names, wanted


# ---- The blob

def called(item, names):
    """An item for people to read."""
    text = re.sub(r"\b\d{6,}\b", lambda n: names.get(int(n[0]), n[0]), item)
    text = re.sub(r"\b(Item|Types|Syntax)\.|record \{id = |generic_args = |\}", "", text)
    return re.sub(r"; \[\]$", "", text)


GROUPS = {"f32_": "floats of 32 bits (src/Float32)", "f64_": "floats of 64 bits", "atomics": "atomics", "vectors": "vectors (SIMD)",
          "runtime_": "a runtime: pages, threads, system calls or thread locals", "run_time_types": "calls through tables that are only known as the code runs",
          "something_else": "something with no name here"}


def refusals(kind, names):
    """What is missing, by group, each with the first statement that needs it."""
    rows = [fields(it) for it in elements(bare(kind).split(" ", 1)[1])]
    if not rows:
        return ["\n    needs a condition, a switch or a size that the core can't compile"]
    first = {}
    for it in rows:
        first.setdefault(it["group"].split(".")[-1], it["statement"])
    return ["\n    needs a piece for %s, as in: %s" % (GROUPS[g], called(text, names)[:300]) for g, text in first.items()]


def survey(build, first, names):
    found, waiting, stopped = {}, first, []
    while waiting:
        rows = build.evaluate([("List Arm64.Survey.Found", "Arm64.Survey.survey Whole " + listed(b)) for b in batches(waiting, 25)])
        rows = [fields(it) for row in rows for it in elements(row)]
        if len(rows) != len(waiting):
            stop("the survey lost an item")
        needs = []
        for item, it in zip(waiting, rows):
            kind = it["kind"].split(".")[-1] if " " not in it["kind"] else bare(it["kind"]).split(" ", 1)[0].split(".")[-1]
            found[item] = (int(it["key"]), kind, int(it["size"]), int(it["align"]))
            if kind not in ("code", "data_"):
                why = {"is_refused": "has what isn't compiled", "is_missing": "has no MIR or layout", "is_writable": "is a static that is written"}[kind]
                stopped.append("%s %s%s" % (called(item, names), why, "".join(refusals(it["kind"], names)) if kind == "is_refused" else ""))
            needs += elements(it["needs"])
        waiting = [it for it in dict.fromkeys(needs) if it not in found]
    if stopped:
        stop("refused:\n" + "\n".join(stopped))
    return found


def tree(rows):
    if not rows:
        return "no_entries"
    at = len(rows) // 2
    key, item, offset = rows[at]
    return "(entry %s %d (record { item = %s; offset = %d }) %s)" % (tree(rows[:at]), key, item, offset, tree(rows[at + 1:]))


def lay(found):
    """An offset for each item: code first, then constants."""
    offsets, cursor, keys = {}, 0, {}
    for item, (key, kind, size, _) in sorted(found.items(), key=lambda it: (it[1][1] != "code", it[1][0])):
        if key in keys:
            stop("two items have the hash %d" % key)
        keys[key] = item
        offsets[item] = cursor
        cursor += (size + 15) // 16 * 16 or 16
    return offsets, cursor


def write_image(path, placed, offsets, names, symbols, total):
    """placed has, for each item in order, its offset, size and cells."""
    with open(path, "w") as out:
        out.write("// Made by kernel/arm64/compile.py. Each number is what antt computed from src/.\n"
                  ".section .text.direct, \"ax\"\n.balign 4096\n.global direct_image\ndirect_image:\n")
        for item, (offset, size, cells) in sorted(placed.items(), key=lambda it: it[1][0]):
            # .org can only go forward, so the assembler stops if two items overlap.
            out.write("\n// %s\n.org direct_image + %d\n" % (called(item, names), offset))
            for name in symbols.get(item, []):
                out.write(".global direct_at_%s\n.set direct_at_%s, %d\n" % (name, name, offset))
            written = 0
            for cell in cells:
                kind, value = cell.split(" ", 1)
                kind = kind.split(".")[-1]
                if kind == "bytes":
                    value = numbers(value)
                    written += len(value)
                    while value:
                        # The words of code, and whole words of data, are easier to read as such.
                        if len(value) >= 4 and written % 4 == 0:
                            now, value = value[:32 if len(value) >= 32 else len(value) // 4 * 4], value[32 if len(value) >= 32 else len(value) // 4 * 4:]
                            out.write(".word " + ", ".join("0x%08x" % int.from_bytes(bytes(now[i:i + 4]), "little") for i in range(0, len(now), 4)) + "\n")
                        else:
                            now, value = value[:16], value[16:]
                            out.write(".byte " + ", ".join(map(str, now)) + "\n")
                elif kind == "empty":
                    written += int(value)
                    out.write(".zero %d\n" % int(value))
                elif kind == "address":
                    written += 8
                    out.write(".quad direct_image + %d\n" % int(value))
                else:
                    stop("a cell of an unknown kind: " + cell[:100])
            if written != size:
                stop("%s has %d bytes and not %d" % (called(item, names), written, size))
        out.write("\n.org direct_image + %d\n.global direct_image_end\ndirect_image_end:\n" % total)


def main(arguments):
    if "--" in arguments:
        at = arguments.index("--")
        arguments, extra = arguments[:at], arguments[at + 1:]
    else:
        extra = []
    if len(arguments) < 2:
        sys.exit(__doc__)
    out, roots = os.path.abspath(arguments[0]), arguments[1:]
    os.makedirs(out, exist_ok=True)
    build, names, wanted = program(out, roots, extra)
    root_item = {i: "Item.function_item record {id = %d; generic_args = []}" % i for i, _ in wanted}
    # The survey says so if a const is among them, which has no MIR of its own.
    found = survey(build, list(root_item.values()), names)
    offsets, total = lay(found)
    build.define("Places", USES + "from RattleMini.Linker.Directory use entry, no_entries\n"
                 "\nabbrev pub entries : Directory.Entries\nentries = %s\n" % tree(sorted((found[i][0], i, offsets[i]) for i in found)))
    order = sorted(found, key=lambda i: offsets[i])
    groups, size = [[]], 0
    for item in order:
        if size > 60000:
            groups.append([])
            size = 0
        groups[-1].append(item)
        size += found[item][2]
    rows = build.evaluate([("List (Option Arm64.Program.Placed)", "Arm64.Program.place_all Whole entries " + listed(g)) for g in groups],
                          "from Build.Places use entries\n")
    placed = {}
    for group, row in zip(groups, rows):
        row = elements(row)
        if len(row) != len(group):
            stop("an item is lost")
        for item, it in zip(group, row):
            it = bare(it)
            if not re.match(r"(\w+\.)*some ", it):
                stop("%s has no code or bytes" % called(item, names))
            it = fields(it.split(" ", 1)[1])
            placed[item] = (int(it["offset"]), int(it["size"]), [bare(c) for c in elements(it["cells"])])
            if placed[item][0] != offsets[item]:
                stop("%s has moved" % called(item, names))
    types = header.Types(sorted(os.path.join(out, "mir", f) for f in os.listdir(out + "/mir") if f.endswith(".mir")), wanted)
    shapes = build.evaluate([("List (Option Arm64.Survey.Shape)", "Arm64.Survey.shapes Whole " + listed(b)) for b in batches(types.terms(), 60)])
    shapes = [bare(it) for row in shapes for it in elements(row)]
    shapes = [None if it.endswith("none") else read_shape(fields(it.split(" ", 1)[1])) for it in shapes]
    symbols = {}
    for i, _ in wanted:
        symbols.setdefault(root_item[i], []).append(types.names[i])
    write_image(out + "/image.S", placed, offsets, names, symbols, total)
    with open(out + "/direct.h", "w") as text:
        text.write(types.header(shapes))
    with open(out + "/symbols", "w") as text:
        for item in order:
            text.write("%d %d %s %s\n" % (offsets[item], found[item][2], found[item][1], called(item, names)))
    code = [i for i in order if found[i][1] == "code"]
    print("%d functions, %d bytes of code, %d constants, %d bytes in all" % (len(code), sum(found[i][2] for i in code), len(order) - len(code), total))


def read_shape(it):
    tags = [None if bare(t).endswith("none") else int(bare(t).split(" ")[-1]) for t in elements(it["tags"])]
    return {"size": int(it["size"]), "align": int(it["align"]), "offsets": [numbers(v) for v in elements(it["offsets"])],
            "tag_start": int(it["tag_start"]), "tag_size": int(it["tag_size"]), "tags": tags}


if __name__ == "__main__":
    main(sys.argv[1:])
