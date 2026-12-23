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
group, category, bytes, and whether NEos lets it wait for its first call (main.c decides the same in the image, at its start)."""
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

def has_init(h, text):
    """Whether NEos starts the module: by the function its header names, its `init`, or its only `.._init` without numbers."""
    if "init" in h: return h["init"] != ""
    alone = re.findall(r"^export func ([A-Za-z0-9_]+)(?![^\n]*\bparam\b)[^\n]*\n(?![ \t]*param )", text, re.M)
    return "init" in alone or len([n for n in alone if n.endswith("_init")]) == 1

def waits(name, group, h, ft, size, exports, text):
    """NEos's app_parkable, app_lazy_at_load and `exports nothing` (shell/shell_host.c), with `disk: 1` in ramload's footer."""
    if group not in ("pass 1", "pass 2"): return False
    if exports == 0: return True
    if ft.get("open", "0") not in ("", "0") or h.get("unload", "").startswith("no"): return False
    if ft.get("park") == "1": return True
    if "category" not in h or h["category"] == "service": return False
    return not (h["category"] in ("system", "device", "input") and has_init(h, text))

def main():
    mods, text_of = {}, {}
    for f in sorted(os.listdir(folder)):
        if not f.endswith(".nb") or f == "gfx_demo.nb": continue
        text = open(os.path.join(folder, f), "rb").read().decode("latin1")
        h = header(text)
        text_of[h["name"]] = text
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
    print("# change it by hand. As in NEos, most of these wait until they are first called: main.c picks them when it comes to `init`.")
    for name in order: print("module modules/" + mods[name][0])
    print("init")
    print("loop")
    for i, a in enumerate(sys.argv):
        if a == "--list":
            with open(sys.argv[i + 1], "w") as out:
                for name in order:
                    f, h, ft, size, exports = mods[name]
                    cat = h.get("category", "-")
                    lazy = waits(name, group[name], h, ft, size, exports, text_of[name])
                    out.write("%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\n" % (name, group[name], cat, size, exports, "waits" if lazy else "starts",
                                                             ft.get("open", "-"), "stub" if "stub" in ft else "-"))

if __name__ == "__main__":
    main()
