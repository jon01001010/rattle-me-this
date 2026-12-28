#!/usr/bin/env python3
"""Writes nb64go.nb: one function that calls every function of NEos's own test module for the 64-bit words (tests/test_nb64.c of its
branch claude/nb64, here as nb64t.nb) with numbers, and counts the answers that are not what Python works out. It prints the count."""
import math, random, struct, sys
M = (1 << 64) - 1
def s64(x): return x - (1 << 64) if x >> 63 else x
def u(x): return x & M
def lo(x): return x & 0xFFFFFFFF
def hi(x): return (x >> 32) & 0xFFFFFFFF
def d(bits): return struct.unpack("<d", struct.pack("<Q", bits))[0]
def b(x): return 0x7FF8000000000000 if x != x else struct.unpack("<Q", struct.pack("<d", x))[0]
def tdiv(a, c): q = abs(a) // abs(c); return -q if (a < 0) != (c < 0) else q
def sat(x, low, high): return 0 if x != x else low if x <= low else high if x >= high else int(x)
def nearest(x): return x if x != x or math.isinf(x) else math.copysign(float(round(x)), x)       # Python rounds halves to even
def fmin(x, y, a, c, least):
    if x != x or y != y: return 0x7FF8000000000000
    if x == 0 and y == 0: return (a | c) if least else (a & c)
    return a if (x < y) == least else c
def whole(f, x): return x if x != x or math.isinf(x) else math.copysign(float(f(x)), x)
ints = [0, 1, 2, 3, 7, 63, 64, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x100000000, 0x7FFFFFFFFFFFFFFF, 1 << 63, M, M - 1, 0x123456789ABCDEF0, 10000000000]
reals = [0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 1.5, 2.5, -2.5, 3.7, -3.7, 1e10, -1e10, 2147483647.5, -2147483649.0, 4294967296.0, 1e19, -1e19, 1e300,
         5e-324, float("inf"), float("-inf"), float("nan"), 0.1, 123456789.125]
small = len(sys.argv) > 2 and sys.argv[2] == "small"
if small: ints, reals = ints[:11] + ints[12:15], reals[:5] + reals[8:9] + reals[12:13] + reals[16:17] + reals[19:23]
rnd = random.Random(64)
ints += [rnd.getrandbits(64) for _ in range(1 if small else 6)]
reals += [d(rnd.getrandbits(64)) for _ in range(1 if small else 4)] + [rnd.uniform(-1e6, 1e6) for _ in range(1 if small else 4)]
cases = []          # (function, arguments, expected answer)
def pair(x): return [lo(x), hi(x)]
def is_(name, args, value): cases.append((name, args + pair(u(value)), 1))
for a in [0, 1, 5, 100000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFF0000]:
    for c in [1, 3, 100000, 0x80000000, 0xFFFFFFFF]:
        x, y = (a ^ (1 << 31)) - (1 << 31), (c ^ (1 << 31)) - (1 << 31)
        is_("prod_is", [a, c], x * y); is_("sum_is", [a, c], x + y); is_("diff_is", [a, c], x - y)
    is_("uext_is", [a], a)
for a in ints:
    cases.append(("wrap_eq", pair(a) + [lo(a)], 1)); cases.append(("is_zero", pair(a), int(a == 0)))
    cases.append(("clz_is", pair(a) + [64 - a.bit_length()], 1))
    cases.append(("ctz_is", pair(a) + [64 if a == 0 else (a & -a).bit_length() - 1], 1))
    cases.append(("pop_is", pair(a) + [bin(a).count("1")], 1))
    is_("l2d_s_is", pair(a), b(float(s64(a)))); is_("l2d_u_is", pair(a), b(float(a)))
    for n in [0, 1, 31, 32, 33, 63, 64, 65]:
        k = n & 63
        is_("shl_is", pair(a) + [n], a << k); is_("shr_u_is", pair(a) + [n], a >> k); is_("shr_s_is", pair(a) + [n], s64(a) >> k)
        is_("rotl_is", pair(a) + [n], (a << k) | (a >> (64 - k))); is_("rotr_is", pair(a) + [n], (a >> k) | (a << (64 - k)))
    for c in ints:
        two = pair(a) + pair(c)
        for name, value in [("lt_s", s64(a) < s64(c)), ("ne_c", a != c), ("gt_s_c", s64(a) > s64(c)), ("le_s_c", s64(a) <= s64(c)),
                            ("ge_s_c", s64(a) >= s64(c)), ("lt_u_c", a < c), ("gt_u_c", a > c), ("le_u_c", a <= c), ("ge_u_c", a >= c)]:
            cases.append((name, two, int(value)))
        is_("and_is", two, a & c); is_("or_is", two, a | c); is_("xor_is", two, a ^ c)
        if c != 0:
            is_("div_u_is", two, a // c); is_("rem_u_is", two, a % c)
            if not (a == 1 << 63 and c == M):
                q = tdiv(s64(a), s64(c)); is_("div_s_is", two, q); is_("rem_s_is", two, s64(a) - q * s64(c))
def div(x, y):
    if y == 0: return float("nan") if x == 0 or x != x else math.copysign(float("inf"), x) * math.copysign(1.0, y)
    return x / y
for x in reals:
    a = b(x) if x == x else 0x7FF0000000000123
    one = pair(a)
    is_("dneg_is", one, a ^ (1 << 63)); is_("dabs_is", one, a & ~(1 << 63)); is_("dsqrt_is", one, b(math.sqrt(x) if x >= 0 else float("nan") if x == x and x != 0 else x))
    is_("floor_is", one, b(whole(math.floor, x))); is_("ceil_is", one, b(whole(math.ceil, x))); is_("trunc_is", one, b(whole(math.trunc, x)))
    is_("nearest_is", one, b(nearest(x)))
    cases.append(("d2i_s_c", one, lo(sat(x, -(1 << 31), (1 << 31) - 1)))); cases.append(("d2i_u_c", one, sat(x, 0, (1 << 32) - 1)))
    is_("d2l_s_is", one, sat(x, -(1 << 63), (1 << 63) - 1)); is_("d2l_u_is", one, sat(x, 0, M))
    f = struct.unpack("<f", struct.pack("<f", x))[0] if abs(x) < 3.4e38 or x != x else math.copysign(float("inf"), x)
    cases.append(("d2f_c", one, 0x7FC00000 if x != x else struct.unpack("<I", struct.pack("<f", f))[0]))
    for y in reals:
        c = b(y) if y == y else 0x7FF0000000000123
        two = one + pair(c)
        try: total, less, times = x + y, x - y, x * y
        except OverflowError: continue
        is_("dadd_is", two, b(total)); is_("dsub_is", two, b(less)); is_("dmul_is", two, b(times)); is_("ddiv_is", two, b(div(x, y)))
        is_("dmin_is", two, fmin(x, y, a, c, True)); is_("dmax_is", two, fmin(x, y, a, c, False))
        is_("copysign_is", two, (a & ~(1 << 63)) | (c & (1 << 63)))
        for name, value in [("deq_c", x == y), ("dne_c", x != y), ("dlt_c", x < y), ("dgt_c", x > y), ("dle_c", x <= y), ("dge_c", x >= y)]:
            cases.append((name, two, int(value)))
for v in [0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 123456789]:
    is_("i2d_s_is", [v], b(float((v ^ (1 << 31)) - (1 << 31)))); is_("i2d_u_is", [v], b(float(v)))
for fb in [0, 0x80000000, 0x3F800000, 0xC0490FDB, 0x7F800000, 0xFF800000, 0x7FC00000, 0x7F800001, 0x00000001, 0x7F7FFFFF]:
    is_("f2d_is", [fb], b(struct.unpack("<f", struct.pack("<I", fb))[0]))

counts = {}
for name, args, _ in cases: counts[name] = len(args)
out = ["// cas9: 1", "// name: nb64go", "// memory: 1", "// public: nb64go", "// extern void host_printnum(i32)"]
out += ["// extern i32 %s(%s)" % (name, ", ".join(["i32"] * n)) for name, n in counts.items()]
out += ["global bad 0"]
# In functions of 200 cases: a function's bytecode has its limits.
parts = [cases[i:i + 200] for i in range(0, len(cases), 200)]
for k, part in enumerate(parts):
    out += ["func part%d" % k]
    for name, args, want in part:
        out += ["  " + " ".join("push %d" % (a - (1 << 32) if a >> 31 else a) for a in args) + " call %s push %d ne global_get bad add global_set bad" % (name, want - (1 << 32) if want >> 31 else want)]
    out += ["end"]
out += ["export func nb64go -> i32", "  push 0 global_set bad"] + ["  call part%d" % k for k in range(len(parts))]
out += ["  global_get bad call host_printnum", "  global_get bad", "end", "// cas10: 1", "// name: nb64go", ""]
open(sys.argv[1], "w").write("\n".join(out))
print("%d cases, %d functions of nb64t called" % (len(cases), len(counts)))
