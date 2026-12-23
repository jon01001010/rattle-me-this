#!/usr/bin/env python3
"""Writes the script of the full image: every module of NEos that this folder carries, in the order NEos's exo kernel loads them.

    order.py [--list FILE] > scripts/full.txt

The order is that of NEos's init/kernel_main.c and shell/shell_host.c (boot_storage, card_load_passes, card_load_one):

  1. `storage`, which the exo kernel reads before anything else (its files are that module);
  2. the modules that ramload's footer names in `first` (draw png bootscreen), then those in `loader` (i64 f64 checker);
  3. pass 1, in the card's order (NEos's tools/qemu/mkcard.py writes the files sorted by name): every module whose category is
     `service` or `library`, or whose header says `unload: no`;
  4. pass 2: the rest, first those with a category that a person opens (app system face document picture program device input
     folder), then the others, each group smallest file first.

modules/gfx_demo.nb is not one of NEos's modules/shell and is left out. --list FILE also writes one line a module: its name, its
group, category, bytes, and whether NEos would let it wait for its first call (the image decides that itself, at its start)."""
import os, re, sys

here = os.path.dirname(os.path.abspath(__file__))
folder = os.path.join(here, "modules")
OPENED = ["app", "system", "face", "document", "picture", "program", "device", "input", "folder"]

def header(text):
    out = {}
    for line in text.split("\n"):
        if not line.startswith("//"): break
        m = re.match(r"//\s*([A-Za-z0-9_]+):\s?(.*)", line)
        if m and m.group(1) not in out: out[m.group(1)] = m.group(2).strip()
    return out

def footer(text):
    out = {}
    at = text.rfind("// cas10:")
    if at < 0: return out
    for line in text[at:].split("\n")[1:]:
        if not line.startswith("//"): break
        m = re.match(r"//\s*([A-Za-z0-9_]+):\s?(.*)", line)
        if m: out[m.group(1)] = m.group(2).strip()
    return out

def short(name):
    """The start of the file's name on the card, as NEos compares them (8.3, capitals)."""
    return name.upper()

def main():
    mods = {}
    for f in sorted(os.listdir(folder)):
        if not f.endswith(".nb") or f == "gfx_demo.nb": continue
        text = open(os.path.join(folder, f), "rb").read().decode("latin1")
        h = header(text)
        mods[h["name"]] = (f, h, footer(text), len(text), len(re.findall(r"^export func ", text, re.M)))
    ram = mods["ramload"][2]
    order, group = [], {}
    def take(name, why):
        if name in mods and name not in group:
            group[name] = why
            order.append(name)
    take("storage", "boot")
    for name in ram.get("first", "").split(): take(name, "first")
    for name in ram.get("loader", "").split(): take(name, "loader")
    for name in sorted(mods, key=lambda n: mods[n][0]):
        h = mods[name][1]
        if h.get("category") in ("service", "library") or h.get("unload", "").startswith("no"): take(name, "pass 1")
    rest = [n for n in mods if n not in group]
    rest.sort(key=lambda n: (0 if mods[n][1].get("category") in OPENED else 1, mods[n][3], short(mods[n][0])))
    for name in rest: take(name, "pass 2")
    print("# Every module of NEos that this folder carries, in the order that NEos's exo kernel loads them. Written by order.py: do not")
    print("# change it by hand. The image reads ramload's footer itself (`disk: 1`), and lets wait what NEos lets wait: see README.md.")
    for name in order: print("module modules/" + mods[name][0])
    print("init")
    print("loop")
    for i, a in enumerate(sys.argv):
        if a == "--list":
            with open(sys.argv[i + 1], "w") as out:
                for name in order:
                    f, h, ft, size, exports = mods[name]
                    cat = h.get("category", "-")
                    has_init = h.get("init", "?") != ""
                    lazy = (group[name] in ("pass 1", "pass 2") and ft.get("open", "0") in ("", "0") and not h.get("unload", "").startswith("no")
                            and "category" in h and cat != "service" and not (has_init and cat in ("system", "device", "input")))
                    out.write("%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\n" % (name, group[name], cat, size, exports, "waits" if lazy else "starts",
                                                             ft.get("open", "-"), "stub" if "stub" in ft else "-"))

if __name__ == "__main__":
    main()
