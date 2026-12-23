#!/usr/bin/env python3
"""Says whether a file of programs is whole, as ../../reference/modules.c writes it: exit status 0 if so.

The drivers have no proof and check nothing, so on a file that was cut short they read past its end. Rattle's own build then reads
whatever is there, and the C stops with a fault. Such a file compares nothing."""
import struct
import sys

data = open(sys.argv[1], "rb").read()
at = 0


def word():
    global at
    if at + 4 > len(data):
        sys.exit(1)
    at += 4
    return struct.unpack_from("<I", data, at - 4)[0]


word()
while word() == 1:
    word()
    for _ in range(word()):
        word()
    for _ in range(word()):
        word()
        size = word()
        at += size
    for _ in range(word()):
        word(), word()
    for _ in range(word()):
        word(), word(), word()
        size = word()
        at += size
    if at > len(data):
        sys.exit(1)
