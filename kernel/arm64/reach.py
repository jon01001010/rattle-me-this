#!/usr/bin/env python3
"""Lists what the roots need: reach.py CRATES NAMES ROOT... -- FILE.mir...

CRATES gets the ids of every item that a root may reach, a line for each file, as `listing terms` reads them. NAMES gets a line `ID NAME`
for each, for messages and for C. A root is a function's path, or a crate or module, which stands for all its functions without generic
arguments. Nothing trusts this list: an item too few stops the build, which then names what is missing, and one too many is ignored.
"""
import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../arm"))
sys.dont_write_bytecode = True
from mirread import Unit  # noqa: E402

split = sys.argv.index("--")
crates, names, roots, files = sys.argv[1], sys.argv[2], sys.argv[3:split], sys.argv[split + 1:]
units = [Unit(path) for path in files]
items = {}
for unit in units:
    items.update(unit.functions)
    items.update(unit.declarations)


def numbers(value):
    waiting = [value]
    while waiting:
        it = waiting.pop()
        if isinstance(it, dict):
            waiting.extend(it.values())
        elif isinstance(it, (tuple, list)):
            waiting.extend(it)
        elif isinstance(it, int) and it in items:
            yield it


wanted = []
for root in roots:
    found = [i for unit in units for i, (name, _, _) in unit.functions.items()
             if name == root or name.startswith(root + "::") and Unit.get(unit.functions[i])["generics"]["count"] == 0]
    if not found:
        sys.exit("reach.py: no function is named %s" % root)
    wanted += found
seen = set(wanted)
waiting = list(wanted)
while waiting:
    for i in numbers(Unit.get(items[waiting.pop()])):
        if i not in seen:
            seen.add(i)
            waiting.append(i)
with open(crates, "w") as out:
    for unit in units:
        out.write(" ".join(str(i) for table in (unit.functions, unit.declarations) for i in table if i in seen) + "\n")
with open(names, "w") as out:
    for i in wanted:
        out.write("root %d %s\n" % (i, items[i][0]))
    for i in sorted(seen):
        out.write("item %d %s\n" % (i, items[i][0]))
