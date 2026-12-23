"""The header for C: every type that the roots use, as Rattle lays it out, and a function for each root.

The names of types, fields and functions are those of ../arm/mir2c.py, so that the same C goes with either route. The sizes and offsets are
what antt computed, with the definitions that the code is made from. The C compiler checks every one of them, so a struct that C lays out
in another way stops the build. What nothing checks is that a field's name goes with its number, and a type's name with the type.

An enum has the field `tag` only if the tag is the variant's number. Of another enum, `NAME_tag(&it)` gives the variant.
"""
from mir2c import Body, Emitter, Program, Refused, used

NUMBER = "RattleLanguage.Syntax."
SCALARS = {"Unit": "unit", "Bool": "bool", "RawPointer": "raw_pointer", "NonNull": "non_null", "Usize": "int RattleLanguage.Syntax.u64",
           "Isize": "int RattleLanguage.Syntax.i64"}
BYTES = {"uint8_t": 1, "int8_t": 1, "uint16_t": 2, "int16_t": 2, "uint32_t": 4, "int32_t": 4, "float": 4,
         "uint64_t": 8, "int64_t": 8, "uint8_t *": 8}


def term(c):
    """A type as antt writes it."""
    kind = c[0]
    if kind == "S":
        name = c[1][0]
        if name in SCALARS:
            text = NUMBER + SCALARS[name]
        elif name == "Int":
            text = "%sint %s%s" % (NUMBER, NUMBER, c[1][1][0].lower())
        else:
            text = "%s%s RattleIeee.Float.%s" % (NUMBER, {"Float": "float", "MaybeNan": "maybe_nan"}[name], c[1][1][0].lower())
        return "(RattleLanguage.Types.scalar (%s))" % text
    if kind in ("I", "W"):
        arguments = "RattleLanguage.Types.no_args"
        for a in reversed(c[2]):
            arguments = "(RattleLanguage.Types.next_arg %s %s)" % (term(a), arguments)
        return "(RattleLanguage.Types.%s %d %s)" % ("instance_of" if kind == "I" else "witness_of", c[1], arguments)
    if kind == "A":
        return "(RattleLanguage.Types.array_of %s %d)" % (term(c[1]), c[2])
    if kind == "M":
        return "(RattleLanguage.Types.maybe_uninit_of %s)" % term(c[1])
    if kind == "C":
        return "(RattleLanguage.Types.a_const %d)" % c[1]
    raise Refused("a type with no value")


def pads(count):
    # A field with no name, so an initializer passes over it.
    return "uint8_t : 8; " * count


class Types:
    def __init__(self, files, roots):
        self.e = Emitter(Program(files))
        self.roots = [(i, ()) for i, _ in roots]
        self.names = {i: self.e.instance(i, (), root=True) for i, _ in roots}
        # mir2c.py names every type that it meets. A body that it refuses is no matter here, but then types that only that body has
        # are missing in the header.
        for key in self.e.todo:
            try:
                Body(self.e, key).emit()
            except Refused:
                pass
        self.listed = list(self.e.types)

    def terms(self):
        return [term(c) for c in self.listed]

    # ---- sizes

    def extent(self, c):
        while c[0] == "M":
            c = c[1]
        if c[0] == "S":
            size = 0 if c[1][0] == "Unit" else BYTES[self.e.scalar_c(c[1])]
            return size, size or 1
        shape = self.shapes[c]
        return shape["size"], shape["align"]

    def ctype(self, c):
        """A field's type. A field of type () takes no room."""
        while c[0] == "M":
            c = c[1]
        return "struct {}" if c == ("S", ("Unit",)) else self.e.cty(c)

    def members(self, types, offsets):
        """The fields in the order that they lie in, and whether that is their own order."""
        rows = sorted(range(len(types)), key=lambda i: (offsets[i], self.extent(types[i])[0], i))
        text, cursor = "", 0
        for i in rows:
            size, align = self.extent(types[i])
            if (cursor + align - 1) // align * align != offsets[i]:
                text += pads(offsets[i] - cursor)
            text += "%s f%d; " % (self.ctype(types[i]), i)
            cursor = offsets[i] + size
        return text, rows == sorted(rows)

    def define(self, c):
        name, shape = self.e.types[c], self.shapes[c]
        checks = ["_Static_assert(sizeof(%s) == %d && _Alignof(%s) == %d, \"%s\");" % (name, shape["size"], name, shape["align"], name)]
        after = ""
        if c[0] == "A":
            return "typedef struct %s { %s a[%d]; } %s;\n%s\n" % (name, self.ctype(c[1]), c[2], name, checks[0])
        variants, _ = self.e.fields(c)
        ordered = True

        def check(path, offset):
            checks.append("_Static_assert(__builtin_offsetof(%s, %s) == %d, \"%s.%s\");" % (name, path, offset, name, path))
        if len(variants) == 1:
            body, ordered = self.members(variants[0], shape["offsets"][0])
            for i, offset in enumerate(shape["offsets"][0]):
                check("f%d" % i, offset)
        else:
            tagged = shape["tags"] == list(range(len(variants))) and shape["tag_size"] in (1, 2, 4, 8)
            end = shape["tag_start"] + shape["tag_size"]
            whole = "uint8_t bytes[%d]; " % shape["size"]
            # Where the fields' union starts. With a tag before it, it is a member of its own, as in mir2c.py's structs.
            used_ = [(o, self.extent(c)[1]) for v, types in enumerate(variants) for o, c in zip(shape["offsets"][v], types)]
            align = max([a for _, a in used_] or [1])
            start = min([o for o, _ in used_] or [0]) // align * align
            apart = tagged and start >= end
            start = start if apart else 0
            inner = ""
            for v, types in enumerate(variants):
                if types:
                    text, own = self.members(types, [o - start for o in shape["offsets"][v]])
                    ordered = ordered and own
                    inner += "struct { %s} v%d; " % (text, v)
                    for i, offset in enumerate(shape["offsets"][v]):
                        check("u.v%d.f%d" % (v, i), offset)
            inner = "union { %s} u; " % inner if inner else ""
            tag = "%suint%d_t tag; " % (pads(shape["tag_start"]), 8 * shape["tag_size"])
            if tagged:
                check("tag", shape["tag_start"])
            if not tagged:
                body = "union { %s%s}; " % (inner, whole)
            elif apart:
                # C may leave the same gap by itself, or need to be told of it.
                body = tag + pads(start - end if (end + align - 1) // align * align != start else 0) + inner
            else:
                body = "union { struct { %s}; %s}; " % (tag, inner)
            ordered = ordered and tagged and apart
            after = self.variant_reader(name, shape, tagged)
        attributes = "aligned(%d)" % shape["align"]
        if not ordered:
            attributes += ", designated_init"       # so that a list of values without names is an error
        return "typedef struct __attribute__((%s)) %s { %s} %s;\n%s\n%s" % (attributes, name, body, name, "\n".join(checks), after)

    def variant_reader(self, name, shape, tagged):
        size = shape["tag_size"]
        if size == 0 or tagged:
            return ""
        head = "static inline uint32_t %s_tag(const %s* it) { uint64_t t = 0; __builtin_memcpy(&t, it->bytes + %d, %d); " % (
            name, name, shape["tag_start"], size)
        host = [v for v, t in enumerate(shape["tags"]) if t is None]
        if len(host) != 1:
            return ""       # then a use of it in C is an error
        return head + "".join("if (t == %dul) return %d; " % (t, v) for v, t in enumerate(shape["tags"]) if t is not None) + "return %d; }\n" % host[0]

    # ---- functions

    def wrapper(self, key):
        """An argument is a word: a scalar itself, and of all else the address, which is a multiple of 8."""
        f = self.e.p.function(key[0])
        env = self.e.p.instantiate(f["generics"], [], self.e.p.name(key[0]))
        types = [used(self.e.p.resolve(env, t), "a parameter's type") for t in f["parameters"]]
        result = used(self.e.p.resolve(env, f["result"]), "a result's type")
        name = self.e.instances[key]
        words, copies = [], ""
        for i, c in enumerate(types):
            if c[0] != "S":
                words.append("(uintptr_t)&a%d" % i)
                copies += "_Alignas(8) %s a%d = l%d; " % (self.e.cty(c), i, i)
            elif c[1][0] in ("Float", "MaybeNan"):
                words.append("rt_bits_of_f32(l%d)" % i)
            elif c[1][0] in ("RawPointer", "NonNull"):
                words.append("(uintptr_t)l%d" % i)
            else:
                words.append("(uint64_t)l%d" % i)
        count = len(words)
        words += ["0"] * (6 - count)
        parameters = ", ".join("%s l%d" % (self.e.cty(c), i) for i, c in enumerate(types)) or "void"
        call = "direct_call(DIRECT_OFFSET(direct_at_%s), words, %d, %%s)" % (name, count)
        kind = self.e.cty(result)
        text = "static inline %s %s(%s) { %suint64_t words[%d] = {%s}; " % (kind, name, parameters, copies, len(words), ", ".join(words))
        if result[0] != "S":
            text += "_Alignas(8) %s made; %s; return made; }" % (kind, call % "&made")
        elif result[1][0] in ("Float", "MaybeNan"):
            text += "return rt_f32_of_bits((uint32_t)%s); }" % (call % "0")
        elif result[1][0] in ("RawPointer", "NonNull"):
            text += "return (uint8_t *)(uintptr_t)%s; }" % (call % "0")
        elif result[1][0] == "Unit":
            text += "%s; return 0; }" % (call % "0")
        else:
            text += "return (%s)%s; }" % (kind, call % "0")
        return "// %s\nextern const char direct_at_%s[];\n%s\n" % (self.e.p.name(key[0]), name, text)

    def header(self, shapes):
        self.shapes = {}
        for c, shape in zip(self.listed, shapes):
            if shape is None:
                raise Refused("antt gives no layout for %s" % self.e.types[c])
            self.shapes[c] = shape
        return "\n".join([
            "// Made by kernel/arm64/compile.py. The names are kernel/arm/mir2c.py's, and the layouts are Rattle's own.",
            "#ifndef DIRECT_H\n#define DIRECT_H\n#include \"rt.h\"\n#pragma GCC diagnostic error \"-Wdesignated-init\"\n",
            "// See direct.S. An offset is a symbol's value, and not an address in this program.",
            "uint64_t direct_call(uint64_t entry, const uint64_t* args, uint64_t count, void* result);",
            "#define DIRECT_OFFSET(symbol) ({ uint64_t rt_o; __asm__(\"movz %0, #:abs_g0_nc:\" #symbol \"\\n\\tmovk %0, #:abs_g1:\" #symbol : \"=r\"(rt_o)); rt_o; })\n",
        ] + [self.define(c) for c in self.listed] + [self.wrapper(key) for key in self.roots] + ["#endif\n"])
