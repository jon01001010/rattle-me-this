#!/usr/bin/env python3
"""The power goes in the middle of a save: cut.py KERNEL8.IMG CARD.img WORK FROM [STEP]

KERNEL8.IMG is built with -DCARD_CUT, CARD.img is as test.sh makes it for `save`. The module cardsave writes a block of 30,000 bytes and a
footer value, which one save brings to its file. The card takes N writes of that save (each 1 to 8 sectors) and no more. Then the same card is
started again. The file must be as before or as after, whole, and FAT must be sound. N goes from FROM on, by STEP, until a save gets through."""
import os, re, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive

def read(card, name): return subprocess.run(["mcopy", "-n", "-i", card + "@@1M", "::MODULES/" + name, "-"], capture_output=True, check=True).stdout

def start(kernel, card, log):
    m = drive.Machine(kernel, log, "1024x768", False, card, True)
    if not m.wait("loop: begins", 60): sys.exit("cut: it did not start, see " + log)
    return m

def rest(m, seconds):
    end = drive.time.time() + seconds
    while drive.time.time() < end: m.read(); drive.time.sleep(0.05)

kernel, original, work, n, step = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]) if len(sys.argv) > 5 else 1
rows = b"".join(b"//| " + bytes(65 + i % 23 for i in range(k * 50, k * 50 + 49)) + b"\n" for k in range(600))
while True:
    card = "%s/cut%d.img" % (work, n)
    shutil.copy(original, card)
    before = read(card, "cardsave.nb").replace(b"// cut: 999999", b"// cut: %-6d" % n)
    open(card + ".nb", "wb").write(before)
    subprocess.run(["mcopy", "-o", "-i", card + "@@1M", card + ".nb", "::MODULES/cardsave.nb"], check=True)
    m = start(kernel, card, card + ".1.log")
    rest(m, 3)                              # what the start itself saves
    m.send(b"call save_both\r")
    ends = m.wait("[save] cardsave: ", 30)
    rest(m, 0.3)
    was_cut = b"card: cut off here" in m.text
    m.stop()
    if not ends: sys.exit("cut %d: nothing was saved" % n)
    m = start(kernel, card, card + ".2.log")
    finished = b"is finished now, from its journal" in m.text
    m.stop()
    after = read(card, "cardsave.nb")
    if after == before: what = "as before"
    elif after.count(rows + b"//| \n// end notes\n") == 1 and b"\n// mood: fine" in after and after.startswith(before[:before.index(b"//| short")]): what = "as after"
    else: sys.exit("cut %d: FAIL: the file is neither as before nor as after, see %s" % (n, card))
    with open(card + ".fat", "wb") as f, open(card, "rb") as c: c.seek(1 << 20); shutil.copyfileobj(c, f)
    fat = subprocess.run(["fsck.vfat", "-n", card + ".fat"], capture_output=True, text=True)
    if fat.returncode: sys.exit("cut %d: FAIL: %s" % (n, fat.stdout))
    print("cut after %d writes: %s%s" % (n, what, ", finished at the next start" if finished else "") if was_cut else "not cut within %d writes: %s" % (n, what), flush=True)
    for end in ("", ".nb", ".fat", ".1.log", ".2.log"): os.remove(card + end)
    if not was_cut: break
    n += step
