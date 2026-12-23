"""Reads the MIR files that `rattle mir` writes.

The format is the compiler's own (`rattle/compiler/mir/src`: `pack.rt`, `derive.rt`, `raw.rt`, and the enums in
`ty.rt`, `rvalue.rt`, `operator.rt`, `body.rt`, `item.rt`, `constant.rt`). A struct is its fields in order, and an
enum is its variant's number in one byte and then its fields. This reader mirrors those declarations by hand, so it
belongs to one version of the compiler, and it refuses a file written by any other.

A value is a tuple whose first element is the variant's name: ("Assign", local, rvalue).
"""
import struct

COMPILER = b"178810e5606b0129"


class Refused(Exception):
    pass


class Reader:
    def __init__(self, data, at=0, end=None):
        self.d, self.at, self.end = data, at, len(data) if end is None else end

    def byte(self):
        if self.at >= self.end:
            raise Refused("the MIR ends too early")
        b = self.d[self.at]
        self.at += 1
        return b

    def take(self, n):
        if self.at + n > self.end:
            raise Refused("the MIR ends too early")
        b = self.d[self.at:self.at + n]
        self.at += n
        return b

    def counted(self):
        n = struct.unpack("<I", self.take(4))[0]
        start = self.at
        self.take(n)
        return Reader(self.d, start, start + n)

    def left(self):
        return self.end - self.at


def r_bool(r):
    return r.byte() != 0


def r_u32(r):
    b = r.byte()
    return b if b < 255 else struct.unpack("<I", r.take(4))[0]


def r_u64(r):
    return struct.unpack("<Q", r.take(8))[0]


def r_u128(r):
    k = r.byte()
    if k == 0:
        return r_u32(r)
    if k == 1:
        return r_u64(r)
    if k == 2:
        low = r_u64(r)
        return low + (r_u64(r) << 64)
    raise Refused("a wide number has kind %d" % k)


def r_i64(r):
    negative = r_bool(r)
    distance = r_u64(r)
    return -1 - distance if negative else distance


def option(inner):
    def read(r):
        k = r.byte()
        if k == 0:
            return None
        if k == 1:
            return inner(r)
        raise Refused("an option has tag %d" % k)
    return read


def pair(a, b):
    return lambda r: (a(r), b(r))


def raw_list(r):
    first = r_u32(r)
    if first == 0:
        return 0, Reader(b"")
    return first - 1, r.counted()


def lst(inner):
    def read(r):
        count, sub = raw_list(r)
        out = [inner(sub) for _ in range(count)]
        if sub.left():
            raise Refused("a list has %d bytes after its last element" % sub.left())
        return out
    return read


def enum(name, variants):
    """variants: a list of (name, [reader, ...]), in the order of the declaration."""
    def read(r):
        tag = r.byte()
        if tag >= len(variants):
            raise Refused("%s has no variant %d" % (name, tag))
        v, fields = variants[tag]
        return (v,) + tuple(f(r) for f in fields)
    return read


def lazy(name):
    return lambda r: globals()[name](r)


r_int_ty = enum("IntTy", [(n, []) for n in "U8 U16 U32 U64 U128 I8 I16 I32 I64 I128".split()])
r_format = enum("Format", [("Binary32", []), ("Binary64", [])])
r_ty = enum("Ty", [("Unit", []), ("Bool", []), ("Usize", []), ("Isize", []), ("RawPointer", []), ("NonNull", []),
                   ("Int", [r_int_ty]), ("Float", [r_format]), ("MaybeNan", [r_format]), ("Term", [r_u32])])
r_term = enum("Term", [("Type", [r_ty]), ("FixedArray", [r_ty, r_u64]), ("FixedSimd", [r_ty, r_u32]),
                       ("MaybeUninit", [r_ty]), ("Named", [r_u64, lst(r_u32)]), ("Const", [r_u64]),
                       ("Array", [r_u32, r_u32]), ("Simd", [r_u32, r_u32]), ("Impl", [r_u64, lst(r_u32)]),
                       ("Part", [r_u32, r_u32]), ("Apply", [r_u32, lst(r_u32)])])
r_mode = enum("Mode", [(n, []) for n in "Strict Wrapping Saturating AnyNan".split()])
r_rounding = enum("Rounding", [(n, []) for n in "TowardZero TowardNegative TowardPositive TiesAway TiesEven".split()])
r_unary = enum("UnaryOp", [("Neg", []), ("Not", []), ("Abs", [r_mode]), ("LeadingZeros", []), ("TrailingZeros", []),
                           ("CountOnes", []), ("SwapBytes", []), ("ReverseBits", []), ("IsNan", []), ("Canonical", []),
                           ("Sqrt", [r_mode]), ("ToWhole", [r_mode, r_rounding])])
r_binary = enum("BinaryOp", [(n, [r_mode]) for n in "Add Sub Mul Div Rem Min Max Minimum Maximum".split()]
                + [(n, []) for n in "CopySign BitAnd BitOr BitXor BitNand".split()]
                + [("Shl", [r_mode]), ("Shr", [r_mode])]
                + [(n, []) for n in "RotateLeft RotateRight BitDeposit BitExtract CarrylessMul Eq Ne Lt Le Gt Ge ThreeWay".split()])
r_wide = enum("WideOp", [(n, []) for n in "OverflowingAdd OverflowingSub OverflowingMul WideningMul WideningCarrylessMul".split()])
r_bulk = enum("BulkOp", [(n, []) for n in "CopyBytes CopyNonoverlapping FillBytes CompareBytes".split()])
r_ordering = enum("Ordering", [("AcquireRelease", []), ("SeqCst", [])])


def r_system_call(r):
    sub = r.counted()
    return bytes(sub.d[sub.at:sub.end])


r_intrinsic = enum("Intrinsic", [
    ("Wide", [r_wide, r_ty]), ("FunnelShl", []), ("FunnelShr", []), ("Select", [r_ty]), ("Repeat", [r_ty]),
    ("BlackBox", [r_ty]), ("Transmute", [r_ty, r_ty]), ("Prefetch", []), ("SpinLoop", []), ("Offset", []),
    ("Distance", []), ("Addr", []), ("WithAddr", []), ("ExposeProvenance", []), ("WithExposedProvenance", []),
    ("MapPages", []), ("UnmapPages", []), ("AtomicLoad", [r_ordering, r_ty]), ("AtomicStore", [r_ordering, r_ty]),
    ("Swap", [r_ordering, r_ty]), ("CompareExchange", [r_ordering, r_ty]), ("Fetch", [r_binary, r_ordering, r_ty]),
    ("Fence", []), ("Spawn", []), ("Wait", []), ("Wake", []), ("SystemCall", [r_system_call]), ("RemapPages", [])])
r_operand = enum("Operand", [("Copy", [r_u32]), ("Constant", [r_ty, r_u64]), ("WideConstant", [r_ty, r_u128])])
r_projection = enum("Projection", [("Field", [r_u32, r_u32]), ("Element", [r_operand]), ("Further", [r_operand]),
                                   ("Unaligned", [])])


def r_place(r):
    return ("Place", r_operand(r), r_ty(r), lst(r_projection)(r))


r_generic_arg = enum("GenericArg", [("Known", [r_u32]), ("FromTable", [r_operand]), ("TablePart", [r_operand, r_u32])])
r_function_ref = enum("FunctionRef", [("Function", [r_u64, lst(r_generic_arg)]),
                                      ("Method", [r_generic_arg, r_u64, r_u32, lst(r_generic_arg)]),
                                      ("Indirect", [r_operand]), ("IndirectC", [r_operand])])
r_rvalue = enum("Rvalue", [
    ("Operand", [r_operand]), ("Unary", [r_unary, r_ty, r_operand]), ("Binary", [r_binary, r_ty, r_operand, r_operand]),
    ("MulAdd", [r_mode, r_ty, r_operand, r_operand, r_operand]), ("Cast", [r_ty, r_ty, r_operand]),
    ("TruncatingCast", [r_ty, r_ty, r_operand]), ("SaturatingCast", [r_ty, r_ty, r_operand]),
    ("BitCast", [r_ty, r_ty, r_operand]), ("RoundingCast", [r_mode, r_ty, r_ty, r_operand]),
    ("ChooseBits", [r_format, r_operand]), ("Construct", [r_ty, r_u32, lst(r_operand)]),
    ("Extract", [r_operand, r_u32, r_u32]), ("VariantOf", [r_operand]), ("Load", [r_place]), ("AddressOf", [r_place]),
    ("VariantAt", [r_place]), ("SizeOf", [r_ty]), ("AlignOf", [r_ty]), ("SizeFrom", [r_generic_arg]),
    ("AlignFrom", [r_generic_arg]), ("ConstValue", [r_u32]), ("IsSame", [r_generic_arg, r_generic_arg]),
    ("FunctionPointer", [r_function_ref]), ("CFunctionPointer", [r_u64]), ("TablePointer", [r_u32]),
    ("StaticPointer", [r_u64]), ("ThreadLocalPointer", [r_u64]), ("Intrinsic", [r_intrinsic, lst(r_operand)])])
r_mask = enum("Mask", [(n, [r_operand]) for n in "TrueLanes TopBits SetBits FirstLanes".split()])


def r_vector_op(r):
    raise Refused("a vector operation")


r_abort = enum("AbortKind", [(n, []) for n in "UserAbort StackOverflow HeapOverflow TypeOverflow TableOverflow".split()])


def r_body(r):
    return lst(lazy("r_statement"))(r)


def r_arm(r):
    return (lst(r_u128)(r), r_body(r))


r_statement = enum("Statement", [
    ("Assign", [r_u32, r_rvalue]), ("Store", [r_place, r_operand]), ("Vector", [r_u32, r_vector_op]),
    ("Bulk", [r_u32, r_bulk, lst(r_operand)]), ("Call", [r_u32, r_function_ref, lst(r_operand)]),
    ("ReadConstant", [r_u32, r_generic_arg, r_u64, r_u32]), ("WithStorage", [r_u32, r_ty, r_body]),
    ("WithWitness", [r_operand, r_u64, lst(r_term), lst(r_ty), r_body]), ("Cond", [r_operand, r_body, r_body]),
    ("Switch", [r_operand, lst(r_arm), r_body]), ("Block", [r_body]), ("Loop", [r_body]), ("Exit", [r_u32]),
    ("Return", [r_operand]), ("Label", [r_u32]), ("Abort", [r_abort]), ("Unreachable", [])])


def r_constants(r):
    count, sub = raw_list(r)
    if count == 0:
        return [("Scalar", ("Int", ("U8",)), b) for b in sub.d[sub.at:sub.end]]
    out = [r_constant(sub) for _ in range(count)]
    if sub.left():
        raise Refused("constants have bytes after their last element")
    return out


def r_repeated(r):
    count, sub = raw_list(r)
    if count != 1:
        raise Refused("a repeated constant has %d elements" % count)
    return r_constant(sub)


r_constant = enum("Constant", [("Scalar", [r_ty, r_u128]), ("Aggregate", [r_ty, r_u32, lazy("r_constants")]),
                               ("Function", [r_u64, lst(r_u32)]), ("Table", [r_u32]), ("Static", [r_u64, r_u64]),
                               ("Repeat", [r_ty, r_u64, lazy("r_repeated")])])


def r_generics(r):
    return {"count": r_u32(r), "terms": lst(r_term)(r)}


r_entry = enum("Entry", [("Start", []), ("Resume", [r_place, r_u32, r_u32])])


def r_function(r):
    return {"generics": r_generics(r), "parameters": lst(r_ty)(r), "result": r_ty(r), "variables": lst(r_ty)(r),
            "entry": r_entry(r), "body": r_body(r)}


def r_repr(r):
    return {"orders": lst(lst(r_u32))(r), "discriminants": lst(r_i64)(r), "tag": option(r_int_ty)(r),
            "align": r_u64(r), "valid": option(pair(r_u64, r_u64))(r)}


def r_type_definition(r):
    return ("Type", {"generics": r_generics(r), "variants": lst(lst(r_ty))(r), "repr": r_repr(r),
                     "hides_niche": r_bool(r)})


def r_method(r):
    return (r_u64(r), lst(r_u32)(r))


r_impl_constant = enum("ImplConstant", [("InStatic", [r_u64]), ("Forwarded", [r_u32, r_u64, r_u32]),
                                        ("ConstParameter", [r_u32])])


def r_impl(r):
    return ("Impl", {"trait": r_u64(r), "generics": r_generics(r), "parts": lst(r_u32)(r),
                     "constants": lst(r_impl_constant)(r), "methods": lst(r_method)(r)})


def r_thread_local(r):
    return ("ThreadLocal", {"terms": lst(r_term)(r), "ty": r_ty(r)})


def r_static(r):
    return ("Static", {"id": r_u64(r), "terms": lst(r_term)(r), "ty": r_ty(r), "initial": r_constant(r),
                       "writable": r_bool(r)})


def r_declaration(r):
    tag = r.byte()
    readers = [r_type_definition, r_impl, r_thread_local, r_static]
    if tag >= 4:
        raise Refused("a declaration has tag %d" % tag)
    return readers[tag](r)


class Unit:
    """One crate's MIR: functions and declarations by id, each with its name. Bodies are decoded when asked for."""

    def __init__(self, path):
        data = open(path, "rb").read()
        head = b"rattle " + COMPILER + b" mir\n"
        if not data.startswith(head):
            raise Refused("%s is not MIR of compiler %s" % (path, COMPILER.decode()))
        r = Reader(data, len(head))
        r.take(r_u64(r))        # the versions of what it was linked against
        r.take(12)              # the limits it was compiled with and the start of the encoding; the size is fixed
        self.path, self.functions, self.declarations = path, {}, {}
        for table, decode in ((self.functions, r_function), (self.declarations, r_declaration)):
            for _ in range(r_u32(r)):
                ident = r_u64(r)
                name = bytes(r.take(r_u32(r))).decode()
                table[ident] = (name, r.counted(), decode)
        # After the unit come the list of the crate's foreign names, which has to be empty, and 8 bytes of checksum,
        # which this reader does not check.
        if r.left() != 9 or r.byte() != 0:
            raise Refused("%s has foreign functions, or bytes that this reader does not know" % path)

    @staticmethod
    def get(entry):
        name, sub, decode = entry
        sub = Reader(sub.d, sub.at, sub.end)
        value = decode(sub)
        if sub.left():
            raise Refused("%s has %d bytes after its end" % (name, sub.left()))
        return value
