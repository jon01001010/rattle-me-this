#!/usr/bin/env python3
"""Translates Rattle's MIR to freestanding C, for the kernel's crates. See README.md for what it covers.

    mir2c.py --out FILE.c [--header FILE.h] [--count] [--proven CRATE,...] [--twice CRATE,...] [--inline NAME,...] [--wide NAME,...] --root NAME ... FILE.mir ...

A root is a function's whole name, such as `route::send`, or a crate or module, which stands for every function in it that
has no generic parameters.

--proven: these crates' functions are only called by proven code, so what they require holds, and the C goes without the checks that
the proofs make needless. --twice: these crates' functions are written twice. The one with the checks is for C and for functions with checks. The other, NAME_bare,
is without them, and only functions without checks call it: there, what it requires is proven. --inline: a copy of these functions goes to
each place that calls them.
--wide: these enums without fields take 8 bytes, not 4. For one that is carried in another enum beside a number of 8 bytes: the compiler
keeps such a result in registers only if all that it can carry is as wide. Nothing else changes.

Every function that a root reaches is copied once for each set of generic arguments, so the C has no generics, no
tables and no witnesses. Anything that the translator does not know stops it with an error. It never guesses.
"""
import re
import sys
from mirread import Unit, Refused

sys.setrecursionlimit(20000)


# ---------------------------------------------------------------------------------------------------------------
# Concrete types. A concrete value of a term is one of:
#   ("S", ty)            a scalar, where ty is the reader's tuple: ("Usize",), ("Int", ("U32",)) ...
#   ("I", id, args)      a named type with its arguments
#   ("W", id, args)      a witness: an impl with its arguments
#   ("C", n)             a const argument
#   ("A", element, n)    an array
#   ("M", inner)         MaybeUninit
#   ("E", why)           a term with no value, which is an error only where it is used

def scalar(ty):
    return ("S", ty)


UNIT, BOOL, USIZE, ISIZE, RAW, NONNULL = (scalar((n,)) for n in "Unit Bool Usize Isize RawPointer NonNull".split())
U32 = scalar(("Int", ("U32",)))
U8 = scalar(("Int", ("U8",)))

INT_BITS = {"U8": 8, "U16": 16, "U32": 32, "U64": 64, "U128": 128, "I8": 8, "I16": 16, "I32": 32, "I64": 64, "I128": 128}


class Program:
    def __init__(self, paths):
        self.functions, self.declarations, self.crates = {}, {}, {}
        for path in paths:
            unit = Unit(path)
            for table, mine in ((unit.functions, self.functions), (unit.declarations, self.declarations)):
                for ident, entry in table.items():
                    if ident in self.functions or ident in self.declarations:
                        raise Refused("two items have the id %x" % ident)
                    mine[ident] = entry
        self._functions, self._declarations, self._parts, self._envs = {}, {}, {}, {}

    def name(self, ident):
        entry = self.functions.get(ident) or self.declarations.get(ident)
        return entry[0] if entry else "%x" % ident

    def function(self, ident):
        if ident not in self._functions:
            if ident not in self.functions:
                raise Refused("a function with id %x is called, and no MIR file has it" % ident)
            self._functions[ident] = Unit.get(self.functions[ident])
        return self._functions[ident]

    def declaration(self, ident):
        if ident not in self._declarations:
            if ident not in self.declarations:
                raise Refused("a declaration with id %x is used, and no MIR file has it" % ident)
            self._declarations[ident] = Unit.get(self.declarations[ident])
        return self._declarations[ident]

    # The environment of an item: its arguments, then the value of each of its terms, which may use the earlier ones.
    def instantiate(self, generics, arguments, what):
        if len(arguments) != generics["count"]:
            raise Refused("%s takes %d generic arguments and is given %d" % (what, generics["count"], len(arguments)))
        env = list(arguments)
        for term in generics["terms"]:
            env.append(self.term(env, term))
        return env

    def lookup(self, env, index):
        if index >= len(env):
            raise Refused("a term index is out of range")
        return env[index]

    def resolve(self, env, ty):
        return self.lookup(env, ty[1]) if ty[0] == "Term" else scalar(ty)

    def term(self, env, term):
        kind = term[0]
        try:
            if kind == "Type":
                return self.resolve(env, term[1])
            if kind == "FixedArray":
                return ("A", self.resolve(env, term[1]), term[2])
            if kind == "MaybeUninit":
                return ("M", self.resolve(env, term[1]))
            if kind == "Named":
                return ("I", term[1], tuple(self.lookup(env, i) for i in term[2]))
            if kind == "Const":
                return ("C", term[1])
            if kind == "Array":
                length = self.lookup(env, term[2])
                if length[0] != "C":
                    return ("E", "an array's length is not a const")
                return ("A", self.lookup(env, term[1]), length[1])
            if kind == "Impl":
                return ("W", term[1], tuple(self.lookup(env, i) for i in term[2]))
            if kind == "Apply":
                witness = self.lookup(env, term[1])
                if witness[0] != "W":
                    return ("E", "Apply of what is not a witness")
                return ("W", witness[1], witness[2] + tuple(self.lookup(env, i) for i in term[2]))
            if kind == "Part":
                return self.part(self.lookup(env, term[1]), term[2])
        except Refused as why:
            return ("E", str(why))
        return ("E", "a term of kind %s, which the translator does not know" % kind)

    def impl_env(self, witness):
        if witness[0] != "W":
            raise Refused("a witness is needed, and found %s" % (witness[0],))
        if witness not in self._envs:
            kind, impl = self.declaration(witness[1])
            if kind != "Impl":
                raise Refused("%s is used as an impl" % self.name(witness[1]))
            self._envs[witness] = None      # a part that needs itself has no value
            self._envs[witness] = (impl, self.instantiate(impl["generics"], list(witness[2]), self.name(witness[1])))
        if self._envs[witness] is None:
            raise Refused("the impl %s needs itself" % self.name(witness[1]))
        return self._envs[witness]

    def part(self, witness, index):
        if witness[0] == "E":
            return witness
        impl, env = self.impl_env(witness)
        if index >= len(impl["parts"]):
            raise Refused("%s has no part %d" % (self.name(witness[1]), index))
        return self.lookup(env, impl["parts"][index])

    def method(self, witness, trait, index):
        impl, env = self.impl_env(witness)
        if impl["trait"] != trait or index >= len(impl["methods"]):
            raise Refused("%s has no method %d of that trait" % (self.name(witness[1]), index))
        function, arguments = impl["methods"][index]
        return function, tuple(self.lookup(env, i) for i in arguments)


def used(value, what):
    """A term's value where it is needed."""
    if value[0] == "E":
        raise Refused("%s has no value: %s" % (what, value[1]))
    return value


# ---------------------------------------------------------------------------------------------------------------
# The C that is written.

INT_C = {"U8": "uint8_t", "U16": "uint16_t", "U32": "uint32_t", "U64": "uint64_t",
         "I8": "int8_t", "I16": "int16_t", "I32": "int32_t", "I64": "int64_t"}
SHORT = {"uint8_t": "u8", "uint16_t": "u16", "uint32_t": "u32", "uint64_t": "u64",
         "int8_t": "i8", "int16_t": "i16", "int32_t": "i32", "int64_t": "i64"}


def clean(name):
    out = "".join(c if c.isalnum() else "_" for c in name)
    while "__" in out:
        out = out.replace("__", "_")
    return out.strip("_")


class Emitter:
    def __init__(self, program):
        self.p = program
        self.types = {}         # concrete -> C name
        self.type_text = []     # definitions, in an order that C accepts
        self.type_names = set()
        self.instances = {}     # (function id, arguments) -> C name
        self.function_names = set()
        self.todo = []
        self.roots = []
        self.prototypes, self.bodies = [], []
        self.proven, self.inlined, self.wide, self.twice = [], [], [], []
        self.statics, self.static_text = {}, []
        self.counts = {}

    def count(self, what):
        self.counts[what] = self.counts.get(what, 0) + 1

    # ---- types

    def scalar_c(self, ty):
        kind = ty[0]
        if kind in ("Unit", "Bool"):
            return "uint8_t"
        if kind == "Usize":
            return "uint64_t"
        if kind == "Isize":
            return "int64_t"
        if kind in ("RawPointer", "NonNull"):
            return "uint8_t *"
        if kind == "Int":
            if ty[1][0] not in INT_C:
                raise Refused("an integer of 128 bits")
            return INT_C[ty[1][0]]
        if kind in ("Float", "MaybeNan"):
            return "float" if ty[1][0] == "Binary32" else "double"
        raise Refused("a scalar of kind %s" % kind)

    def is_proven(self, name):
        """Whether the function belongs to a crate that only proven code calls (--proven). An element's address is taken only after its
        index was checked, by whoever takes it."""
        return bool(self.proven) and name.startswith(tuple(crate + "_" for crate in self.proven) + ("core_slice_element_of_",))

    def mangle(self, c):
        kind = c[0]
        if kind == "S":
            t = c[1]
            if t[0] == "Int":
                return t[1][0].lower()
            if t[0] in ("Float", "MaybeNan"):
                return ("f" if t[0] == "Float" else "n") + t[1][0][6:]
            return {"Unit": "unit", "Bool": "bool", "Usize": "usize", "Isize": "isize", "RawPointer": "ptr",
                    "NonNull": "nonnull"}[t[0]]
        if kind in ("I", "W"):
            return "_".join([clean(self.p.name(c[1]))] + ["of"] * bool(c[2]) + [self.mangle(a) for a in c[2]])
        if kind == "C":
            return str(c[1])
        if kind == "A":
            return "array%d_%s" % (c[2], self.mangle(c[1]))
        if kind == "M":
            return "maybe_" + self.mangle(c[1])
        raise Refused("a name for a term with no value: %s" % (c[1],))

    def fresh(self, wanted, taken):
        name, n = wanted, 1
        while name in taken:
            n += 1
            name = "%s_%d" % (wanted, n)
        taken.add(name)
        return name

    def fields(self, c):
        """The field types of each variant of a named type or an array's element."""
        kind, definition = self.p.declaration(c[1])
        if kind != "Type":
            raise Refused("%s is used as a type" % self.p.name(c[1]))
        env = self.p.instantiate(definition["generics"], list(c[2]), self.p.name(c[1]))
        return [[self.p.resolve(env, f) for f in variant] for variant in definition["variants"]], definition["repr"]

    def cty(self, c):
        c = used(c, "a type")
        kind = c[0]
        if kind == "S":
            return self.scalar_c(c[1])
        if kind == "M":
            return self.cty(c[1])       # the same bytes, whether or not they are a value yet
        if c in self.types:
            return self.types[c]
        if kind == "A":
            element = self.cty(c[1])
            name = self.fresh(self.mangle(c), self.type_names)
            self.types[c] = name
            self.type_text.append("typedef struct %s { %s a[%d]; } %s;" % (name, element, c[2], name))
            return name
        if kind != "I":
            raise Refused("a %s is used as a type" % {"W": "witness", "C": "const"}.get(kind, kind))
        variants, repr_ = self.fields(c)
        if repr_["tag"] is not None or repr_["discriminants"] or repr_["valid"] is not None:
            raise Refused("%s has a repr with a tag, discriminants or a valid range" % self.p.name(c[1]))
        if not variants:
            raise Refused("%s has no variants" % self.p.name(c[1]))
        parts = [[self.cty(f) for f in variant] for variant in variants]     # these are complete before this one
        name = self.fresh(self.mangle(c), self.type_names)
        self.types[c] = name

        def members(types):
            return " ".join("%s f%d;" % (t, i) for i, t in enumerate(types))
        if len(variants) == 1:
            body = members(parts[0]) or "uint8_t nothing;"
        else:
            # (--wide: see the top of the file.)
            body = "uint64_t tag;" if self.p.name(c[1]) in self.wide and not any(parts) else "uint32_t tag;"
            inner = " ".join("struct { %s } v%d;" % (members(p), i) for i, p in enumerate(parts) if p)
            if inner:
                body += " union { %s } u;" % inner
        self.type_text.append("typedef struct %s { %s } %s;" % (name, body, name))
        return name

    def shape(self, c):
        """What a type is in C, with what changes no byte taken away: MaybeUninit, and a struct around a single field."""
        c = used(c, "a type")
        if c[0] == "S":
            return self.scalar_c(c[1])
        if c[0] == "M":
            return self.shape(c[1])
        if c[0] == "A":
            return ("A", self.shape(c[1]), c[2])
        if c[0] == "I":
            variants, _ = self.fields(c)
            if len(variants) == 1 and len(variants[0]) == 1:
                return self.shape(variants[0][0])
            return c
        raise Refused("the shape of what is not a type")

    def variant_count(self, c):
        if c[0] == "I":
            return len(self.fields(c)[0])
        raise Refused("a variant of what is not a named type")

    def field(self, c, variant, index):
        """A field's type, and how C reaches it from the value."""
        c = used(c, "a type")
        if c[0] == "M":
            c = c[1]
        if c[0] == "A":
            raise Refused("a field of an array by number")      # arrays are reached with Element
        if c[0] != "I":
            raise Refused("a field of a scalar")
        variants, _ = self.fields(c)
        if variant >= len(variants) or index >= len(variants[variant]):
            raise Refused("%s has no field %d in variant %d" % (self.p.name(c[1]), index, variant))
        path = ".f%d" % index if len(variants) == 1 else ".u.v%d.f%d" % (variant, index)
        return variants[variant][index], path

    def constant(self, c, bits, in_static=False):
        if c[0] == "M":
            if bits != 0:
                raise Refused("a constant of MaybeUninit that is not 0")
            return "(%s){0}" % self.cty(c) if c[1][0] != "S" else "0"
        if c[0] != "S":
            raise Refused("a constant that is not a scalar")
        t = c[1]
        kind = t[0]
        if kind == "Unit":
            if bits != 0:
                raise Refused("a unit constant that is not 0")
            return "0"
        if kind == "Bool":
            if bits > 1:
                raise Refused("a bool constant above 1")
            return str(bits)
        if kind in ("Usize", "Isize") or kind == "Int":
            ctype = self.scalar_c(t)
            width = 64 if kind != "Int" else INT_BITS[t[1][0]]
            if bits >> width:
                raise Refused("a constant wider than its type")
            if ctype.startswith("int"):
                return "((%s)(u%s)%dull)" % (ctype, ctype, bits)
            return "((%s)%dull)" % (ctype, bits)
        if kind in ("RawPointer",):
            if bits != 0:
                raise Refused("a pointer constant that is not null")
            return "((uint8_t *)0)"
        if kind in ("Float", "MaybeNan"):
            wide = self.scalar_c(t) == "double"
            if bits >> (64 if wide else 32):
                raise Refused("a float constant wider than its type")
            if in_static:
                raise Refused("a float in a static")
            return "rt_f64_of_bits(%dull)" % bits if wide else "rt_f32_of_bits(%dul)" % bits
        raise Refused("a constant of kind %s" % kind)

    # ---- statics

    def static(self, ident):
        if ident not in self.statics:
            kind, item = self.p.declaration(ident)
            if kind != "Static":
                raise Refused("%s is used as a static" % self.p.name(ident))
            self.statics[ident] = None
            env = self.p.instantiate({"count": 0, "terms": item["terms"]}, [], self.p.name(ident))
            c = used(self.p.resolve(env, item["ty"]), "a static's type")
            name = self.fresh(clean(self.p.name(ident)), self.function_names)
            text = self.initial(env, item["initial"], c)
            self.static_text.append("// %s\nstatic %s%s %s = %s;" % (self.p.name(ident), "" if item["writable"] else "const ",
                                                                     self.cty(c), name, text))
            self.statics[ident] = name
        if self.statics[ident] is None:
            raise Refused("the static %s needs itself" % self.p.name(ident))
        return self.statics[ident]

    def initial(self, env, constant, c):
        """A C initializer for a value of type c."""
        kind = constant[0]
        self.count("constant " + kind)
        inner = c[1] if c[0] == "M" else c
        if kind == "Scalar":
            if used(self.p.resolve(env, constant[1]), "a constant's type") != c:
                raise Refused("a constant of another type than its place")
            return self.constant(c, constant[2], True)
        if kind == "Static":
            if c not in (RAW, NONNULL):
                raise Refused("a static's address where no pointer belongs")
            return "(uint8_t *)&%s + %d" % (self.static(constant[1]), constant[2])
        if kind == "Aggregate":
            if used(self.p.resolve(env, constant[1]), "a constant's type") != c:
                raise Refused("a constant of another type than its place")
            if inner[0] == "A":
                if constant[2] != 0 or len(constant[3]) != inner[2]:
                    raise Refused("an array constant of the wrong length")
                if not constant[3]:
                    return "{}"
                return "{{%s}}" % ", ".join(self.initial(env, x, inner[1]) for x in constant[3])
            if inner[0] != "I":
                raise Refused("an aggregate constant of a scalar type")
            variants, _ = self.fields(inner)
            variant = constant[2]
            if variant >= len(variants) or len(constant[3]) != len(variants[variant]):
                raise Refused("a constant with the wrong number of fields")
            self.cty(c)
            parts = ", ".join(self.initial(env, x, f) for x, f in zip(constant[3], variants[variant]))
            if len(variants) == 1:
                return "{%s}" % (parts or "0")
            if not parts:
                return "{.tag = %d}" % variant
            return "{.tag = %d, .u.v%d = {%s}}" % (variant, variant, parts)
        if kind == "Repeat":
            if used(self.p.resolve(env, constant[1]), "a constant's type") != inner[1] if inner[0] == "A" else True:
                raise Refused("a repeated constant of another type than the array's elements")
            if inner[0] != "A" or constant[2] != inner[2]:
                raise Refused("a repeated constant of the wrong length")
            if inner[2] == 0:
                return "{}"
            return "{{[0 ... %d] = %s}}" % (inner[2] - 1, self.initial(env, constant[3], inner[1]))
        raise Refused("a constant of kind %s" % kind)


    # ---- functions

    def instance(self, ident, arguments, root=False, bare=False):
        key = (ident, tuple(arguments))
        wanted = clean(self.p.name(ident))
        # --twice: the copy without checks, for a function without checks that calls it.
        twice = bare and wanted.startswith(tuple(crate + "_" for crate in self.twice))
        if twice:
            key += ("bare",)
        if key not in self.instances:
            for a in arguments:
                used(a, "a generic argument of %s" % self.p.name(ident))
            if arguments:
                wanted += "_of_" + "_".join(self.mangle(a) for a in arguments)
            if twice:
                wanted += "_bare"
            self.instances[key] = self.fresh(wanted, self.function_names)
            self.todo.append(key)
            if root:
                self.roots.append(key)
        return self.instances[key]

    def add_root(self, spec):
        found = 0
        for ident, entry in self.p.functions.items():
            name = entry[0]
            if name == spec or name.startswith(spec + "::"):
                if self.p.function(ident)["generics"]["count"] == 0:
                    self.instance(ident, (), root=True)
                    found += 1
        if not found:
            raise Refused("no function is named %s" % spec)

    def run(self):
        done = 0
        while done < len(self.todo):
            key = self.todo[done]
            done += 1
            try:
                Body(self, key).emit()
            except Refused as why:
                raise Refused("in %s: %s" % (self.p.name(key[0]), why))


class Body:
    """One copy of one function."""

    def __init__(self, emitter, key):
        self.e, self.p, self.key = emitter, emitter.p, key
        self.is_bare = len(key) == 3 or emitter.is_proven(emitter.instances[key])
        self.f = self.p.function(key[0])
        self.env = self.p.instantiate(self.f["generics"], list(key[1]), self.p.name(key[0]))
        self.local_types = [self.p.resolve(self.env, t) for t in self.f["parameters"] + self.f["variables"]]
        self.used_locals = set()
        self.lines = []
        self.labels = 0
        self.scopes = []        # the labels of the blocks and loops around the statement at hand
        self.storage = []       # (name, C type)
        self.depth = 1

    def out(self, text):
        self.lines.append("    " * self.depth + text)

    def ty(self, ty):
        return used(self.p.resolve(self.env, ty), "a type")

    def local(self, n):
        if n >= len(self.local_types):
            raise Refused("local %d does not exist" % n)
        used(self.local_types[n], "the type of local %d" % n)
        self.used_locals.add(n)
        return "l%d" % n

    # ---- operands

    def operand(self, op):
        """The C expression, and the concrete type."""
        if op[0] == "Copy":
            return self.local(op[1]), self.local_types[op[1]]
        c = self.ty(op[1])
        return self.e.constant(c, op[2]), c

    def typed(self, op, ty, what):
        text, c = self.operand(op)
        want = self.ty(ty)
        if c != want and not (set((c, want)) <= {RAW, NONNULL}):
            raise Refused("%s has another type than its operation says" % what)
        return text

    def generic(self, arg):
        if arg[0] != "Known":
            raise Refused("a generic argument that is read from a table at run time (%s)" % arg[0])
        return self.p.lookup(self.env, arg[1])

    def callee(self, ref):
        if ref[0] == "Function":
            return self.e.instance(ref[1], [self.generic(a) for a in ref[2]], bare=self.is_bare)
        if ref[0] == "Method":
            witness = used(self.generic(ref[1]), "a witness")
            function, arguments = self.p.method(witness, ref[2], ref[3])
            return self.e.instance(function, list(arguments) + [self.generic(a) for a in ref[4]], bare=self.is_bare)
        raise Refused("a call through a pointer (%s)" % ref[0])

    # ---- places

    def place(self, place):
        """A C lvalue, and its concrete type."""
        _, pointer, ty, projections = place
        text, c = self.operand(pointer)
        if c not in (RAW, NONNULL):
            raise Refused("a place whose pointer is not a pointer")
        c = self.ty(ty)
        lvalue = "(*(%s *)%s)" % (self.e.cty(c), text)
        for projection in projections:
            kind = projection[0]
            self.e.count("projection " + kind)
            if kind == "Field":
                c, path = self.e.field(c, projection[1], projection[2])
                lvalue += path
            elif kind == "Further":
                index, ic = self.operand(projection[1])
                if ic not in (USIZE, ISIZE, scalar(("Int", ("U64",))), scalar(("Int", ("I64",)))):
                    raise Refused("Further by what is not 64 bits")
                lvalue = "(*(&%s + %s))" % (lvalue, index)
            elif kind == "Element":
                if c[0] == "M":
                    c = c[1]
                if c[0] != "A":
                    raise Refused("Element of what is not an array")
                index, ic = self.operand(projection[1])
                if ic != USIZE:
                    raise Refused("Element by what is not a usize")
                lvalue = "%s.a[rt_index(%s, %dull)]" % (lvalue, index, c[2])
                c = c[1]
            else:
                raise Refused("a projection of kind %s" % kind)
        return lvalue, c

    # ---- values

    def int_name(self, c):
        """The short name of an integer type, for the helpers of rt.h, or None."""
        if c[0] != "S" or c[1][0] not in ("Usize", "Isize", "Int"):
            return None
        return SHORT[self.e.scalar_c(c[1])]

    def is_float(self, c):
        return c[0] == "S" and c[1][0] in ("Float", "MaybeNan")

    def binary(self, op, ty, left, right):
        name = op[0]
        mode = op[1][0] if len(op) > 1 else None
        c = self.ty(ty)
        a = self.typed(left, ty, "a left operand")
        b, bc = self.operand(right)
        self.e.count("binary %s%s on %s" % (name, " " + mode if mode else "", self.e.mangle(c)))
        compare = {"Eq": "==", "Ne": "!=", "Lt": "<", "Le": "<=", "Gt": ">", "Ge": ">="}
        n = self.int_name(c)
        if name in ("Shl", "Shr"):
            if n is None or self.int_name(bc) is None:
                raise Refused("a shift of or by something other than an integer")
            if mode not in ("Strict", "Wrapping"):
                raise Refused("a shift in mode %s" % mode)
            if self.int_name(bc)[0] == "i":
                b = "rt_amount(%s)" % b if mode == "Strict" else "(uint64_t)%s" % b
            return "rt_%s_%s_%s(%s, %s)" % (name.lower(), mode.lower(), n, a, b)
        if bc != c and not (set((c, bc)) <= {RAW, NONNULL}):
            raise Refused("the operands of %s have two types" % name)
        if name in compare:
            if n or c == BOOL or c in (RAW, NONNULL) or (self.is_float(c) and c[1][0] == "MaybeNan"):
                return "(uint8_t)(%s %s %s)" % (a, compare[name], b)
            raise Refused("a comparison of %s" % self.e.mangle(c))
        if n:
            ctype = self.e.scalar_c(c[1])
            if name in ("Add", "Sub", "Mul"):
                if mode == "Strict":
                    return "rt_%s_%s(%s, %s)" % (name.lower(), n, a, b)
                if mode == "Wrapping":
                    sign = {"Add": "+", "Sub": "-", "Mul": "*"}[name]
                    return "(%s)((uint64_t)%s %s (uint64_t)%s)" % (ctype, a, sign, b)
            if name in ("Div", "Rem") and mode == "Strict":
                return "rt_%s_%s(%s, %s)" % (name.lower(), n, a, b)
            if name in ("BitAnd", "BitOr", "BitXor"):
                return "(%s)(%s %s %s)" % (ctype, a, {"BitAnd": "&", "BitOr": "|", "BitXor": "^"}[name], b)
            if name in ("Min", "Max") and mode == "Strict":
                return "(%s %s %s ? %s : %s)" % (b, "<" if name == "Min" else ">", a, b, a)
        if c == BOOL and name in ("BitAnd", "BitOr", "BitXor"):
            return "(uint8_t)(%s %s %s)" % (a, {"BitAnd": "&", "BitOr": "|", "BitXor": "^"}[name], b)
        if c == scalar(("MaybeNan", ("Binary32",))) and mode == "Strict" and name in ("Add", "Sub", "Mul", "Div"):
            return "rt_%s_n32(%s, %s)" % (name.lower(), a, b)
        # (Which NaN a sum of doubles gives is the processor's choice. No RT_NAN_AS_X86 for them: `pairs` gives one NaN for all.)
        if c == scalar(("MaybeNan", ("Binary64",))) and mode == "Strict" and name in ("Add", "Sub", "Mul", "Div"):
            return "(%s %s %s)" % (a, {"Add": "+", "Sub": "-", "Mul": "*", "Div": "/"}[name], b)
        raise Refused("the operation %s%s on %s" % (name, " " + mode if mode else "", self.e.mangle(c)))

    def unary(self, op, ty, source):
        name = op[0]
        c = self.ty(ty)
        a = self.typed(source, ty, "an operand")
        self.e.count("unary %s on %s" % (name, self.e.mangle(c)))
        n = self.int_name(c)
        if name == "Not" and c == BOOL:
            return "(uint8_t)!%s" % a
        if name == "Not" and n:
            return "(%s)~%s" % (self.e.scalar_c(c[1]), a)
        if name == "Neg" and n and n[0] == "i":
            return "rt_sub_%s(0, %s)" % (n, a)
        if name == "Neg" and c == scalar(("MaybeNan", ("Binary32",))):
            return "(-%s)" % a
        if name == "Sqrt" and op[1][0] == "Strict" and c == scalar(("MaybeNan", ("Binary32",))):
            return "rt_sqrt_n32(%s)" % a
        if n == "u64" and name in ("LeadingZeros", "TrailingZeros", "CountOnes"):
            return "rt_%s_u64(%s)" % ({"LeadingZeros": "clz", "TrailingZeros": "ctz", "CountOnes": "ones"}[name], a)
        F64 = scalar(("Float", ("Binary64",)))
        whole = {"TowardZero": "trunc", "TowardNegative": "floor", "TowardPositive": "ceil", "TiesEven": "roundeven"}
        if c in (F64, scalar(("MaybeNan", ("Binary64",)))) and name == "ToWhole" and op[1][0] == "Strict" and op[2][0] in whole:
            return "__builtin_%s(%s)" % (whole[op[2][0]], a)
        if c in (F64, scalar(("MaybeNan", ("Binary64",)))) and name == "IsNan":
            return "(uint8_t)(%s != %s)" % (a, a)
        if name == "Neg" and c == scalar(("MaybeNan", ("Binary64",))):
            return "(-%s)" % a
        if name == "Sqrt" and op[1][0] == "Strict" and c == scalar(("MaybeNan", ("Binary64",))):
            return "__builtin_sqrt(%s)" % a
        raise Refused("the operation %s on %s" % (name, self.e.mangle(c)))

    def cast(self, kind, source_ty, target_ty, source, mode=None):
        a = self.typed(source, source_ty, "a cast's operand")
        f, t = self.ty(source_ty), self.ty(target_ty)
        self.e.count("%s from %s to %s" % (kind, self.e.mangle(f), self.e.mangle(t)))
        fn, tn = self.int_name(f), self.int_name(t)
        F32, N32 = scalar(("Float", ("Binary32",))), scalar(("MaybeNan", ("Binary32",)))
        if kind == "Cast" and tn and (fn or f == BOOL):
            return "RT_CAST(%s, %s)" % (self.e.scalar_c(t[1]), a)
        if kind == "TruncatingCast" and tn and (fn or f == BOOL):
            return "(%s)%s" % (self.e.scalar_c(t[1]), a)
        if kind == "SaturatingCast" and f == F32 and tn == "i32":
            return "rt_saturate_f32_i32(%s)" % a
        if kind == "BitCast" and f == F32 and tn == "u32":
            return "rt_bits_of_f32(%s)" % a
        if kind == "BitCast" and fn == "u32" and t == F32:
            return "rt_f32_of_bits(%s)" % a
        if kind == "RoundingCast" and mode == "Strict" and f == F32 and t == N32:
            return a
        if kind == "RoundingCast" and mode == "Strict" and fn == "i32" and t == N32:
            return "(float)%s" % a
        F64, N64 = scalar(("Float", ("Binary64",))), scalar(("MaybeNan", ("Binary64",)))
        if kind == "SaturatingCast" and f == F64 and tn in ("i32", "u32", "i64", "u64"):
            return "rt_saturate_f64_%s(%s)" % (tn, a)
        if kind == "BitCast" and f == F64 and tn == "u64":
            return "rt_bits_of_f64(%s)" % a
        if kind == "BitCast" and fn == "u64" and t == F64:
            return "rt_f64_of_bits(%s)" % a
        if kind == "RoundingCast" and mode == "Strict" and f == F64 and t == N64:
            return a
        if kind == "RoundingCast" and mode == "Strict" and fn in ("i32", "u32", "i64", "u64") and t == N64:
            return "(double)%s" % a
        if kind == "RoundingCast" and mode == "Strict" and f in (F32, N32) and t == N64:
            return "(double)%s" % a
        if kind == "RoundingCast" and mode == "Strict" and f in (F64, N64) and t == N32:
            return "(float)%s" % a
        raise Refused("a %s%s from %s to %s" % (kind, " " + mode if mode else "", self.e.mangle(f), self.e.mangle(t)))

    def construct(self, ty, variant, sources):
        c = self.ty(ty)
        values = [self.operand(s) for s in sources]
        inner = c[1] if c[0] == "M" else c
        name = self.e.cty(c)
        if inner[0] == "A":
            if variant != 0 or len(values) != inner[2] or any(vc != inner[1] for _, vc in values):
                raise Refused("an array is built from the wrong elements")
            return "(%s){{%s}}" % (name, ", ".join(v for v, _ in values)) if values else "(%s){}" % name
        if inner[0] != "I":
            raise Refused("a scalar is constructed")
        variants, _ = self.e.fields(inner)
        if variant >= len(variants) or len(values) != len(variants[variant]):
            raise Refused("%s is built with the wrong number of fields" % name)
        for (_, vc), fc in zip(values, variants[variant]):
            if vc != fc and not (set((vc, fc)) <= {RAW, NONNULL}):
                raise Refused("%s is built from a field of another type" % name)
        if len(variants) == 1:
            return "(%s){%s}" % (name, ", ".join(v for v, _ in values) or "0")
        if not values:
            return "(%s){.tag = %d}" % (name, variant)
        return "(%s){.tag = %d, .u.v%d = {%s}}" % (name, variant, variant, ", ".join(v for v, _ in values))

    def extract(self, source, variant, index):
        if source[0] != "Copy":
            raise Refused("a field of a constant")
        text, c = self.operand(source)
        inner = c[1] if c[0] == "M" else c
        if inner[0] == "A":
            if variant != 0 or index >= inner[2]:
                raise Refused("an array has no such element")
            return "%s.a[%d]" % (text, index)
        _, path = self.e.field(c, variant, index)
        if self.e.variant_count(inner) > 1:
            return "(*RT_VARIANT(&%s, %d))%s" % (text, variant, path)
        return text + path

    def variant_of(self, text, c):
        inner = c[1] if c[0] == "M" else c
        if inner[0] != "I":
            raise Refused("the variant of what is not a named type")
        return "((uint32_t)%s.tag)" % text if self.e.variant_count(inner) > 1 else "((uint32_t)0)"

    def intrinsic(self, name, sources):
        values = [self.operand(s) for s in sources]
        self.e.count("intrinsic " + name[0])
        pointers = (RAW, NONNULL)
        if name[0] == "Addr" and len(values) == 1 and values[0][1] in pointers:
            return "(uint64_t)(uintptr_t)%s" % values[0][0]
        if name[0] == "WithAddr" and len(values) == 2 and values[0][1] in pointers and values[1][1] == USIZE:
            return "(uint8_t *)(uintptr_t)%s" % values[1][0]
        if name[0] == "Repeat" and len(values) == 1:
            c = self.ty(name[1])
            if c[0] != "A" or values[0][1] != c[1]:
                raise Refused("Repeat of another type than the array's elements")
            return "RT_REPEAT(%s, %s, %d)" % (self.e.cty(c), values[0][0], c[2])
        if name[0] == "Transmute" and len(values) == 1:
            f, t = self.ty(name[1]), self.ty(name[2])
            if values[0][1] != f:
                raise Refused("Transmute of another type than it says")
            # Only between types that are the same bytes in C whatever the compiler: see `shape`.
            if self.e.shape(f) != self.e.shape(t):
                raise Refused("a Transmute from %s to %s, which may not be the same bytes in C" % (self.e.mangle(f), self.e.mangle(t)))
            return "RT_TRANSMUTE(%s, %s, %s)" % (self.e.cty(t), self.e.cty(f), values[0][0])
        raise Refused("the intrinsic %s" % name[0])

    def rvalue(self, rv):
        kind = rv[0]
        self.e.count("rvalue " + kind)
        if kind == "Operand":
            return self.operand(rv[1])[0]
        if kind == "Unary":
            return self.unary(rv[1], rv[2], rv[3])
        if kind == "Binary":
            return self.binary(rv[1], rv[2], rv[3], rv[4])
        if kind in ("Cast", "TruncatingCast", "SaturatingCast", "BitCast"):
            return self.cast(kind, rv[1], rv[2], rv[3])
        if kind == "RoundingCast":
            return self.cast(kind, rv[2], rv[3], rv[4], rv[1][0])
        if kind == "ChooseBits":
            return self.typed(rv[2], ("MaybeNan", rv[1]), "ChooseBits' operand")
        if kind == "Construct":
            return self.construct(rv[1], rv[2], rv[3])
        if kind == "Extract":
            return self.extract(rv[1], rv[2], rv[3])
        if kind == "VariantOf":
            if rv[1][0] != "Copy":
                raise Refused("the variant of a constant")
            return self.variant_of(*self.operand(rv[1]))
        if kind == "Load":
            return self.place(rv[1])[0]
        if kind == "AddressOf":
            return "(uint8_t *)&%s" % self.place(rv[1])[0]
        if kind == "VariantAt":
            return self.variant_of(*self.place(rv[1]))
        if kind == "SizeOf":
            return "(uint64_t)sizeof(%s)" % self.e.cty(self.ty(rv[1]))
        if kind == "AlignOf":
            return "(uint64_t)_Alignof(%s)" % self.e.cty(self.ty(rv[1]))
        if kind == "ConstValue":
            c = used(self.p.lookup(self.env, rv[1]), "a const")
            if c[0] != "C":
                raise Refused("ConstValue of what is not a const")
            return "((uint64_t)%dull)" % c[1]
        if kind == "StaticPointer":
            return "(uint8_t *)&%s" % self.e.static(rv[1])
        if kind == "Intrinsic":
            return self.intrinsic(rv[1], rv[2])
        raise Refused("an rvalue of kind %s" % kind)

    # ---- statements

    def exit(self, depth):
        if depth >= len(self.scopes):
            raise Refused("an Exit that leaves the function")
        scope = self.scopes[-1 - depth]
        scope[2] = True
        return "goto %s;" % scope[1]

    def body(self, statements):
        for s in statements:
            self.statement(s)

    def nested(self, statements):
        self.depth += 1
        self.body(statements)
        self.depth -= 1

    def statement(self, s):
        kind = s[0]
        self.e.count("statement " + kind)
        if kind == "Assign":
            value = self.rvalue(s[2])
            self.out("%s = %s;" % (self.local(s[1]), value))
        elif kind == "Store":
            lvalue, c = self.place(s[1])
            value, vc = self.operand(s[2])
            if vc != c and not (set((c, vc)) <= {RAW, NONNULL}) and not (c[0] == "M" and c[1] == vc):
                raise Refused("a store of another type than the place's")
            self.out("%s = %s;" % (lvalue, value))
        elif kind == "Bulk":
            values = [self.operand(o) for o in s[3]]
            self.e.count("bulk " + s[2][0])
            pointers = (RAW, NONNULL)
            if len(values) != 3 or values[0][1] not in pointers or values[2][1] != USIZE:
                raise Refused("a bulk operation with other operands than a pointer, a second, and a size")
            if self.local_types[s[1]] != UNIT:
                raise Refused("a bulk operation with a result")
            a, b, n = (v for v, _ in values)
            if s[2][0] == "CopyNonoverlapping" and values[1][1] in pointers:
                self.out("rt_copy_apart(%s, %s, %s);" % (a, b, n))
            elif s[2][0] == "CopyBytes" and values[1][1] in pointers:
                self.out("rt_copy(%s, %s, %s);" % (a, b, n))
            elif s[2][0] == "FillBytes" and values[1][1] == U8:
                self.out("rt_fill(%s, %s, %s);" % (a, b, n))
            else:
                raise Refused("the bulk operation %s" % s[2][0])
            self.out("%s = 0;" % self.local(s[1]))
        elif kind == "Call":
            name = self.callee(s[2])
            arguments = ", ".join(self.operand(o)[0] for o in s[3])
            self.out("%s = %s(%s);" % (self.local(s[1]), name, arguments))
        elif kind == "WithStorage":
            c = self.ty(s[2])
            name = "s%d" % len(self.storage)
            self.storage.append((name, self.e.cty(c)))
            if self.local_types[s[1]] not in (RAW, NONNULL):
                raise Refused("storage whose local is not a pointer")
            self.out("%s = (uint8_t *)&%s;" % (self.local(s[1]), name))
            self.out("{")
            self.nested(s[3])
            self.out("}")
        elif kind == "Cond":
            text, c = self.operand(s[1])
            if c != BOOL:
                raise Refused("a condition that is not a bool")
            self.out("if (%s) {" % text)
            self.nested(s[2])
            if s[3]:
                self.out("} else {")
                self.nested(s[3])
            self.out("}")
        elif kind == "Switch":
            text, c = self.operand(s[1])
            if self.int_name(c) is None:
                raise Refused("a switch on what is not an integer")
            width = int(self.int_name(c)[1:])
            self.out("switch (%s) {" % text)
            seen = set()
            for keys, arm in s[2]:
                for key in keys:
                    if key in seen or key >> width:
                        raise Refused("a switch with a key twice, or one wider than its operand")
                    seen.add(key)
                    self.out("case %dull:" % key)
                self.out("{")
                self.nested(arm)
                self.out("} break;")
            self.out("default: {")
            self.nested(s[3])
            self.out("}")
            self.out("}")
        elif kind in ("Block", "Loop"):
            self.labels += 1
            scope = [kind, "%s%d" % ("out" if kind == "Block" else "again", self.labels), False]
            self.scopes.append(scope)
            if kind == "Loop":
                self.out("for (;;) {")
                at = len(self.lines)
                self.nested(s[1])
                if scope[2]:
                    self.lines.insert(at, "    " * self.depth + scope[1] + ":;")
                self.out("}")
            else:
                self.out("{")
                self.nested(s[1])
                self.out("}")
                if scope[2]:
                    self.out(scope[1] + ":;")
            self.scopes.pop()
        elif kind == "Exit":
            self.out(self.exit(s[1]))
        elif kind == "Return":
            text, c = self.operand(s[1])
            want = self.ty(self.f["result"])
            if c != want and not (set((c, want)) <= {RAW, NONNULL}):
                raise Refused("a return of another type than the function's")
            self.out("return %s;" % text)
        elif kind == "Abort":
            self.out("rt_abort(%d);" % "UserAbort StackOverflow HeapOverflow TypeOverflow TableOverflow".split().index(s[1][0]))
        elif kind == "Unreachable":
            self.out("rt_fault();")
        else:
            raise Refused("a statement of kind %s" % kind)

    def emit(self):
        e = self.e
        if self.f["entry"][0] != "Start":
            raise Refused("a coroutine")
        name = e.instances[self.key]
        result = e.cty(self.ty(self.f["result"]))
        count = len(self.f["parameters"])
        parameters = ", ".join("%s l%d" % (e.cty(used(self.local_types[i], "a parameter's type")), i)
                               for i in range(count)) or "void"
        self.body(self.f["body"])
        linkage = "" if self.key in e.roots else "static inline __attribute__((always_inline)) " if name in e.inlined or name.endswith("_bare") and name[:-5] in e.inlined else "static "
        declared = "%s%s %s(%s)" % (linkage, result, name, parameters)
        # A root that is named with --inline is declared as the others, so every file can call it. Where its text is, it is put in
        # place: that is for C that is compiled together with this file.
        head = "inline __attribute__((always_inline)) " + declared if self.key in e.roots and name in e.inlined else declared
        generic = ", ".join(e.mangle(a) for a in self.key[1])
        note = "// %s%s" % (self.p.name(self.key[0]), " with " + generic if generic else "")
        e.prototypes.append((self.key in e.roots, note, declared + ";"))
        text = [note, head, "{"]
        for n in sorted(self.used_locals):
            if n >= count:
                c = self.local_types[n]
                inner = c[1] if c[0] == "M" else c
                zero = "0" if inner[0] == "S" else "{}" if inner[0] == "A" and inner[2] == 0 else "{0}"
                text.append("    %s l%d = %s;" % (e.cty(c), n, zero))
        for storage, ctype in self.storage:
            text.append("    %s %s;" % (ctype, storage))
        text += self.lines
        text += ["    rt_fault();", "}", ""]
        text = AFTER.sub(r"\1 = rt_after_u64(\1, \2);", "\n".join(text))
        if self.is_bare:
            text = CHECKS.sub(lambda m: "RTP" + m[1] if m[1] else "rtp" + m[2], text).replace("rt_fault();", "rtp_FAULT();")
        e.bodies.append(text)


# A slice's length less an index, less 1: the check of the index, which MIR makes in two steps.
AFTER = re.compile(r"\b(l\d+) = rt_sub_u64\(\1, ([^;]*)\);\n\s*\1 = rt_sub_u64\(\1, \(\(uint64_t\)1ull\)\);")
CHECKS = re.compile(r"\bRT(_CAST|_VARIANT)\b|\brt(_(?:add|sub|mul|div|rem|after|shl_strict|shr_strict)_[ui]\d+)\b")


def write(emitter, out, header, command):
    top = "// Written by kernel/arm/mir2c.py from Rattle's MIR. Do not edit. No proof covers this file.\n// %s\n" % command
    types = "\n".join(emitter.type_text)
    public = "\n".join("%s\n%s" % (note, proto) for is_root, note, proto in emitter.prototypes if is_root)
    private = "\n".join(proto for is_root, note, proto in emitter.prototypes if not is_root)
    guard = "MIR2C_TYPES"
    shared = "#ifndef %s\n#define %s\n#include \"rt.h\"\n\n%s\n\n%s\n#endif\n" % (guard, guard, types, public)
    if header:
        with open(header, "w") as f:
            f.write(top + shared)
    with open(out, "w") as f:
        f.write(top + shared + "\n" + private + "\n\n" + "\n".join(emitter.static_text) + "\n" + "\n".join(emitter.bodies))


def main(argv):
    out = header = None
    roots, paths, count, proven, inlined, wide, twice = [], [], False, [], [], [], []
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "--out":
            out = args.pop(0)
        elif a == "--header":
            header = args.pop(0)
        elif a == "--root":
            roots.append(args.pop(0))
        elif a == "--proven":
            proven = args.pop(0).split(",")
        elif a == "--inline":
            inlined = args.pop(0).split(",")
        elif a == "--twice":
            twice = args.pop(0).split(",")
        elif a == "--wide":
            wide = args.pop(0).split(",")
        elif a == "--count":
            count = True
        elif a.startswith("--"):
            sys.exit("mir2c: unknown option %s" % a)
        else:
            paths.append(a)
    if not out or not roots or not paths:
        sys.exit(__doc__)
    try:
        emitter = Emitter(Program(paths))
        emitter.proven, emitter.inlined, emitter.wide = proven, [name.replace("::", "_") for name in inlined], wide
        emitter.twice = twice
        for root in roots:
            emitter.add_root(root)
        emitter.run()
    except Refused as why:
        sys.exit("mir2c: refused: %s" % why)
    write(emitter, out, header, "mir2c.py " + " ".join("--root " + r for r in roots))
    if count:
        print("%d functions, %d types" % (len(emitter.bodies), len(emitter.type_text)))
        for what in sorted(emitter.counts):
            print("%6d %s" % (emitter.counts[what], what))


if __name__ == "__main__":
    main(sys.argv)
