#!/usr/bin/env python3
"""Compares NEos's hardware check with ours, call for call.

    cc -O2 reference/hardwares.c -o /tmp/hardwares-neos && /tmp/hardwares-neos > /tmp/hardwares-neos.txt
    # hardwares.rt is built with Rattle against hardware/src/lib.rt, unproved, and run into /tmp/hardwares-ours.txt
    python3 reference/hardwares.py /tmp/hardwares-neos.txt /tmp/hardwares-ours.txt

The answers have to be the same, except in the two places where NEos leaves something to the driver:

1. A register that the kernel's own list has, and the footer's `dma_regs` doesn't. NEos writes the module's number into it as it is.
2. A write that would let a transfer run out of the module's area. This script keeps the registers itself, and checks for each such
   refusal that the write would have done so. It also checks that our registers never hold a transfer outside the area, and counts
   how often NEos's do.
"""
import sys

PAIRS = [(0x3F980514 + 0x20 * k, 0x3F980510 + 0x20 * k) for k in range(8)] + [(0x3F980914 + 0x20 * k, 0x3F980910 + 0x20 * k) for k in range(8)]
MASK = 0x7FFFF

def outside(registers, pair, base, room):
    """Whether the controller, with what these registers hold, could reach a byte outside the area."""
    address, length = registers.get(pair[0], 0), registers.get(pair[1], 0) & MASK
    return not (base <= address and address + length <= base + room)

neos = [line.split() for line in open(sys.argv[1])]
ours = [line.split() for line in open(sys.argv[2])]
count = {"same": 0, "kernel's list": 0, "length": 0, "unexplained": 0}
kinds = {}
writes = went = neos_outside = neos_modules = 0
ours_registers, neos_registers, taken, base, room = {}, {}, set(), 0, 0
bad_module = False
at = 0
for theirs in neos:
    while ours[at][0] == "X":
        ours_registers[int(ours[at][1])] = int(ours[at][2])
        for pair in PAIRS:
            if int(ours[at][1]) in pair:
                taken.add(pair)
        at += 1
    mine = ours[at]
    at += 1
    kinds[mine[0]] = kinds.get(mine[0], 0) + 1
    if mine[0] == "O":
        neos_modules += bad_module
        assert mine == theirs, (mine, theirs)
        base, room = 0x02000000 + (int(mine[1]) % 8) * 0x200000, int(mine[3]) if mine[4] == "1" else 0
        ours_registers, neos_registers, taken, bad_module = {}, {}, set(), False
        count["same"] += 1
        continue
    if mine[0] != "W":
        assert mine == theirs, (mine, theirs)
        count["same"] += 1
        continue
    writes += 1
    bar = mine.index("|")
    answer, why, listed = mine[:bar], int(mine[bar + 1]), mine[bar + 2] == "1"
    bar = theirs.index("|")
    their_answer, named = theirs[:bar], theirs[bar + 1] == "1"
    assert answer[:3] == their_answer[:3], (mine, theirs)
    if their_answer[3] == "G":
        neos_registers[int(their_answer[1])] = int(their_answer[4])
        if any(outside(neos_registers, pair, base, room) for pair in PAIRS if int(their_answer[1]) in pair):
            neos_outside += 1
            bad_module = True
    if answer[3] == "G":
        went += 1
        ours_registers[int(answer[1])] = int(answer[4])
        for pair in PAIRS:
            if int(answer[1]) in pair:
                assert pair in taken, mine
    for pair in taken:
        assert not outside(ours_registers, pair, base, room), (mine, pair)
    if answer == their_answer:
        count["same"] += 1
    elif listed and not named:
        count["kernel's list"] += 1
        assert their_answer[3] == "G" and their_answer[4] == their_answer[2], (mine, theirs)
    elif why == 3 and their_answer[3] == "G":
        tried = dict(ours_registers)
        tried[int(their_answer[1])] = int(their_answer[4])
        assert any(outside(tried, pair, base, room) for pair in PAIRS if int(their_answer[1]) in pair), (mine, theirs)
        count["length"] += 1
    else:
        count["unexplained"] += 1
        print("differs:", " ".join(theirs), "/", " ".join(mine))
neos_modules += bad_module
assert at == len(ours)
print(len(neos), "calls:", ", ".join(f"{n} {k}" for k, n in sorted(kinds.items())))
print(count["same"], "answers are the same")
print(count["kernel's list"], "differ because the kernel's own list has the register and the footer doesn't")
print(count["length"], "differ because the transfer would leave the module's area; each was checked to do so")
print(count["unexplained"], "differ for no reason")
print(went, "of", writes, "writes went with us. After each, no pair of registers that the module reaches held a transfer outside its area.")
print("With NEos,", neos_outside, "writes left such a transfer in the registers, in", neos_modules, "of the 600 modules.")
sys.exit(count["unexplained"] > 0)
