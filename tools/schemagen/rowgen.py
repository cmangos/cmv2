# SPDX-License-Identifier: MIT
"""A character's rows as they cross the link, in src/common/link/include/cm/link/msg/gen/:

  RowSupport.h     the descriptor types (RowDomain, WireColumn), the change containers (RowsChange, OneChange, SetChange,
                   ChildSetChange) and the field helpers over the link's codec (Codec.h)
  CharacterRows.h  per table that travels: its row struct and key, the bounded codec of each (fields()), the registry by
                   version (row_domains(expansion)), the image (CharacterRows), the difference (CharacterChanges), an item
                   with its children (ItemRows), and their checks against a version
  RowVectors.h     test vectors: a row of each domain and its bytes (encoded here, in Python, independently of the C++
                   codec), the same with every nullable column absent, and refused bytes

They are a pure function of the description (schema/character/). Their fingerprint is the SHA-256 of the outputs themselves,
each written with a mark in its place.

The format of a row: the columns that travel, in their order, minus the scope columns (what the message already says: the
character, or the holder of an item), each little-endian: I16/I32/I64 (and TIME, DURATION_*) two's complement, U8/U16/U32/U64
unsigned, REALM one byte, BOOL one byte 0 or 1, F64 IEEE 754 double (finite), TEXT(n) u16 byte length + UTF-8 (n characters at
most, no NUL), BITS and BYTES u16 length + bytes (u32 above 64 KiB). A nullable column is one byte 0 (absent) or 1 (present),
then the value. A value outside the description's bounds does not encode nor decode.
"""
import hashlib
import struct
import zlib

import dsl
import model

GEN_DIR = model.ROOT / "src/common/link/include/cm/link/msg/gen"
MARK = "@@wire-fingerprint@@"      # in the outputs while their fingerprint is computed
NAMESPACE = "cm::link::msg::gen"

# The versions of the description (model.VERSION_BITS), as the link names them (Expansion) and as people do.
EXPANSION = {"v": "classic", "t": "tbc", "w": "wotlk"}
VERSION_NAME = {"v": "1.12.1", "t": "2.4.3", "w": "3.3.5a"}
DEFAULT_MAX_ROWS = 0xFFFF          # a list's count on the wire (u16), when the description gives no max_rows
CPP_KEYWORDS = {"auto", "bool", "case", "char", "class", "default", "delete", "do", "double", "else", "enum", "export",
                "float", "for", "friend", "if", "int", "long", "namespace", "new", "operator", "private", "public",
                "register", "return", "short", "signed", "static", "struct", "switch", "template", "this", "union",
                "unsigned", "using", "virtual", "void", "while", "self", "io"}

NATURAL = {"i16": (-2**15, 2**15 - 1), "i32": (-2**31, 2**31 - 1), "i64": (-2**63, 2**63 - 1), "u8": (0, 2**8 - 1),
           "u16": (0, 2**16 - 1), "u32": (0, 2**32 - 1), "u64": (0, 2**64 - 1), "boolean": (0, 1)}
CPP_TYPE = {"i16": "std::int16_t", "i32": "std::int32_t", "i64": "std::int64_t", "u8": "std::uint8_t",
            "u16": "std::uint16_t", "u32": "std::uint32_t", "u64": "std::uint64_t", "boolean": "bool", "f64": "double",
            "text": "std::string", "bytes": "std::vector<std::uint8_t>", "bits": "std::vector<std::uint8_t>"}
PACK = {"i16": "<h", "i32": "<i", "i64": "<q", "u8": "<B", "u16": "<H", "u32": "<I", "u64": "<Q", "f64": "<d"}


class WireError(model.DescriptionError):
    pass


def camel(name):
    return "".join(part.capitalize() for part in name.split("_"))


def cpp_int(v):
    if v == -2**63:
        return "(-9223372036854775807 - 1)"
    if v >= 2**63:
        return f"{v}ULL"
    if v >= 2**31 or v < -2**31:
        return f"{v}LL"
    return str(v)


def cpp_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


# ----------------------------------------------------------------------------------------------- the model of the wire

def wire_type(c):
    """The wire encoding of a column (its kind, from the description's type)."""
    name = c.type.name
    if name == "BOOL":
        return "boolean"
    if name in ("U8", "REALM"):
        return "u8"
    if name in ("U16", "U32", "U64"):
        return name.lower()
    if name in ("I16", "I32", "I64"):
        return name.lower()
    if name == "CHARACTER_ID":
        return "i32"
    kind = c.type.kind
    if kind == "int":
        return "i64"        # TIME, DURATION_*
    if kind == "real":
        return "f64"
    if kind == "text":
        return "text"
    if kind == "bytes":
        return "bits" if c.type.bits else "bytes"
    raise WireError(f"{c.table.name}.{c.name}: {c.type.name} cannot travel")


def bounds(c):
    """(min, max) of an integer column on the wire: the description's range within the wire type's."""
    w = wire_type(c)
    if w not in NATURAL:
        return None, None
    lo, hi = NATURAL[w]
    if w == "u64":
        return lo, hi           # the bits of a wire value: every value
    if c.lo is not None:
        lo = max(lo, c.lo)
    if c.hi is not None:
        hi = min(hi, c.hi)
    return lo, hi


class Domain:
    def __init__(self, t, ident):
        self.t, self.id, self.name = t, ident, t.name
        self.cpp = camel(t.name)
        self.parent = None          # Domain
        self.children = []
        self.scope = set()          # columns the context gives (the character, the holder)
        self.cols = []              # wire columns, in the table's order
        self.key = []               # wire key: names
        self.parent_key = []        # child: its columns naming the parent row, in the parent's key order
        self.parent_map = {}        # child column -> parent column
        self.op = None
        self.where = None           # character, holder
        self.versions = t.versions
        self.max_rows = t.max_rows or DEFAULT_MAX_ROWS

    @property
    def has_key_struct(self):
        return self.op != "bits" and bool(self.key)

    def col(self, name):
        for c in self.cols:
            if c.name == name:
                return c
        raise WireError(f"{self.name}: {name} is not a wire column")

    def index(self, name):
        return [c.name for c in self.cols].index(name)


def domains(m):
    """The tables that travel in a character's differences, in the order of application (parents first)."""
    tables = [t for t in m.tables if t.travels]
    out, by_name = [], {}
    for i, t in enumerate(tables, start=1):
        d = Domain(t, i)
        if t.parent:
            if t.parent not in by_name:
                raise WireError(f"{t.name}: parent {t.parent} does not travel, or comes after it")
            d.parent = by_name[t.parent]
            d.parent.children.append(d)
        # Scope: a column naming a table that does not travel (the character, the item's holder), or naming the parent
        # through a column that is scope there.
        for c in t.columns:
            for fk in c.fks:
                p = m.table(fk.parent)
                pc = fk.pcols[fk.cols.index(c.name)]
                if not p.travels:
                    d.scope.add(c.name)
                elif p.name in by_name and pc in by_name[p.name].scope:
                    d.scope.add(c.name)
        of_character = any(fk.parent == model.CHARACTER for fk in t.fks)
        d.where = d.parent.where if d.parent else ("character" if of_character else "holder")
        d.scope = {name for name in d.scope if t.col(name).wire}   # what a row would carry, and the message gives
        d.cols = [c for c in t.columns if c.wire and c.name not in d.scope]
        for c in d.cols:
            if c.name in CPP_KEYWORDS:
                raise WireError(f"{t.name}.{c.name}: a C++ keyword")
            wire_type(c)
        if t.diff == dsl.ITEMS:
            if not t.uniques:
                raise WireError(f"{t.name}: an ITEMS domain needs its durable id as a UNIQUE")
            d.op, d.key = "items", list(t.uniques[0])
        else:
            d.key = [k for k in t.key if k not in d.scope]
            values = [c for c in d.cols if c.name not in d.key]
            if t.diff == dsl.ONE:
                d.op = "bits" if (not d.key and values and all(c.type.bits for c in values)) else "one"
            elif t.diff == dsl.ROWS:
                d.op = "rows"
            elif t.diff == dsl.SET:
                d.op = "child_set" if d.parent else "set"
            else:
                raise WireError(f"{t.name}: diff {t.diff}")
        for k in d.key:
            d.col(k)
        if d.parent:
            fk = next(f for f in t.fks if f.parent == d.parent.name)
            mapping = {c: pc for c, pc in zip(fk.cols, fk.pcols) if c not in d.scope}
            if sorted(mapping.values()) != sorted(d.parent.key):
                raise WireError(f"{t.name}: its key to {d.parent.name} ({list(mapping.values())}) is not the "
                                f"parent's wire key ({d.parent.key})")
            back = {pc: c for c, pc in mapping.items()}
            d.parent_key = [back[pc] for pc in d.parent.key]
            d.parent_map = mapping
            if d.op == "one" and sorted(d.key) != sorted(d.parent_key):
                raise WireError(f"{t.name}: a child's ONE domain is keyed by its parent")
        out.append(d)
        by_name[t.name] = d
    if len(out) > 255:
        raise WireError("more than 255 domains: a domain id is one byte")
    return out


def wire_rules(d):
    names = {c.name for c in d.cols}
    return [r for r in d.t.rules if r.a in names and r.b in names]


def domain_versions_text(mask):
    return " ".join(VERSION_NAME[v] for v, bit in model.VERSION_BITS.items() if mask & bit)


# ----------------------------------------------------------------------------------------------- C++: fields()

def field_lines(c, ref, indent):
    """The statements that encode or decode one column's value `ref` (not its presence)."""
    w = wire_type(c)
    lo, hi = bounds(c)
    nlo, nhi = NATURAL.get(w, (None, None))
    out = []
    if w == "boolean":
        out.append(f"io.boolean({ref});")
    elif w in ("u8", "u16", "u32"):
        t = CPP_TYPE[w]
        if (lo, hi) != (nlo, nhi):
            out.append(f"io.{w}({ref}, {t}{{{lo}}}, {t}{{{hi}}});")
        else:
            out.append(f"io.{w}({ref});")
    elif w == "u64":
        out.append(f"io.u64({ref});")
    elif w in ("i16", "i32", "i64"):
        out.append(f"wire::i16(io, {ref});" if w == "i16" else f"io.{w}({ref});")
        cond = []
        if lo > nlo:
            cond.append(f"{ref} >= {cpp_int(lo)}")
        if hi < nhi:
            cond.append(f"{ref} <= {cpp_int(hi)}")
        if cond:
            out.append(f"io.require({' && '.join(cond)});")
    elif w == "f64":
        out.append(f"wire::f64(io, {ref});")
    elif w == "text":
        out.append(f"wire::text(io, {ref}, {c.type.length});")
    elif w == "bits":
        out.append(f"wire::bits(io, {ref}, {c.type.length});")
    elif w == "bytes":
        out.append(f"wire::bytes(io, {ref}, {c.type.length}, {c.type.exact or 0});")
    if c.enum is not None and w != "boolean":
        out.append("io.require(" + " || ".join(f"{ref} == {cpp_int(v)}" for v in c.enum) + ");")
    return [indent + line for line in out]


def column_lines(c, indent):
    ref = f"self.{c.name}"
    if not c.null:
        return field_lines(c, ref, indent)
    inner = field_lines(c, "value", "")
    if len(inner) == 1:
        return [f"{indent}wire::optional(io, {ref}, [&io](auto& value) {{ {inner[0]} }});"]
    lines = [f"{indent}wire::optional(io, {ref}, [&io](auto& value) {{"]
    lines += [f"{indent}    {line}" for line in inner]
    lines.append(f"{indent}}});")
    return lines


def rule_line(r, d, indent):
    a, b = d.col(r.a), d.col(r.b)

    def present(c):
        return f"self.{c.name}.has_value()" if c.null else "true"
    if r.kind == "same_null":
        return f"{indent}io.require({present(a)} == {present(b)});"
    raise WireError(f"{d.name}: unknown rule {r.kind}")


def default_of(c):
    """The C++ initializer of a column: its default, else the lowest value it may take (0 when allowed)."""
    w = wire_type(c)
    if c.null:
        return ""
    if c.default is not None and not isinstance(c.default, str):
        if w == "boolean":
            return "true" if c.default else "false"
        if w == "f64":
            return repr(float(c.default))
        return cpp_int(int(c.default))
    if w in ("text", "bits", "bytes"):
        return ""
    if w == "f64":
        return "0.0"
    if w == "boolean":
        return "false"
    if c.enum is not None:
        return cpp_int(0 if 0 in c.enum else c.enum[0])
    lo, hi = bounds(c)
    return cpp_int(lo if lo > 0 else (hi if hi < 0 else 0))


def default_value(c):
    """The Python value a column holds when a version does not have it (NULL, or its default)."""
    if c.null:
        return None
    w = wire_type(c)
    if c.default is not None and not isinstance(c.default, str):
        return bool(c.default) if w == "boolean" else (float(c.default) if w == "f64" else int(c.default))
    if w in ("text",):
        return ""
    if w in ("bits", "bytes"):
        return b""
    if w == "f64":
        return 0.0
    if w == "boolean":
        return False
    if c.enum is not None:
        return 0 if 0 in c.enum else c.enum[0]
    lo, hi = bounds(c)
    return lo if lo > 0 else (hi if hi < 0 else 0)


def member_decl(c):
    t = CPP_TYPE[wire_type(c)]
    if c.null:
        return f"std::optional<{t}> {c.name};"
    init = default_of(c)
    return f"{t} {c.name}{{{init}}};" if init else f"{t} {c.name};"


def is_default_expr(c):
    if c.null:
        return f"!{c.name}.has_value()"
    v = default_value(c)
    w = wire_type(c)
    if w in ("text", "bits", "bytes"):
        return f"{c.name}.empty()"
    if w == "boolean":
        return f"{c.name} == {'true' if v else 'false'}"
    if w == "f64":
        return f"{c.name} == {repr(float(v))}"
    return f"{c.name} == {cpp_int(v)}"


def doc_lines(text, prefix="// ", width=116):
    words, lines, line = text.split(), [], prefix
    for w in words:
        if len(line) + len(w) + 1 > width and line != prefix:
            lines.append(line.rstrip())
            line = prefix
        line += w + " "
    if line.strip() != prefix.strip():
        lines.append(line.rstrip())
    return lines


def row_struct(d):
    L = []
    L += doc_lines(f"{d.name} (domain {d.id}, {d.op}{', child of ' + d.parent.name if d.parent else ''}; "
                   f"{domain_versions_text(d.versions)}): {d.t.doc}")
    L.append(f"struct {d.cpp}Row")
    L.append("{")
    for c in d.cols:
        doc = c.d.doc
        L.append(f"    {member_decl(c)}" + (f" // {doc}" if doc and len(doc) < 70 else ""))
    L.append("")
    L.append("    static void fields(auto& self, auto& io)")
    L.append("    {")
    for c in d.cols:
        L += column_lines(c, "        ")
    for r in wire_rules(d):
        L.append(rule_line(r, d, "        "))
    L.append("    }")
    if d.has_key_struct:
        L.append(f"    [[nodiscard]] {d.cpp}Key key() const")
        L.append("    {")
        L.append(f"        return {{{', '.join(f'.{k} = {k}' for k in d.key)}}};")
        L.append("    }")
    if d.parent:
        p = d.parent
        L.append(f"    [[nodiscard]] {p.cpp}Key parent_key() const")
        L.append("    {")
        L.append(f"        return {{{', '.join(f'.{d.parent_map[k]} = {k}' for k in d.parent_key)}}};")
        L.append("    }")
    L.append("    // The wire column of the first value the version (its bit) does not have, or -1.")
    L.append("    [[nodiscard]] int fits(std::uint8_t version) const")
    L.append("    {")
    absent = [(i, c) for i, c in enumerate(d.cols) if c.versions != 7]
    if not absent:
        L.append("        (void)version;")
    for i, c in absent:
        L.append(f"        if ((version & {c.versions}U) == 0 && !({is_default_expr(c)}))")
        L.append(f"            return {i};")
    L.append("        return -1;")
    L.append("    }")
    L.append("    // f(wire column index, value) for every wire column, in order: the binding to the store's tables")
    L.append("    // (RowDomain::columns[i].table_column), to write a row (const) or to read one (not const).")
    for const in (" const", ""):
        L.append("    template <class F>")
        L.append(f"    void visit(F&& f){const}")
        L.append("    {")
        for i, c in enumerate(d.cols):
            L.append(f"        f(std::uint16_t{{{i}}}, {c.name});")
        L.append("    }")
    L.append(f"    friend bool operator==({d.cpp}Row const&, {d.cpp}Row const&) = default;")
    L.append("};")
    L.append("")
    return L


def key_struct(d):
    L = [f"// The key of {d.name} on the wire" + (" (its durable id)" if d.op == "items" else "") + "."]
    L.append(f"struct {d.cpp}Key")
    L.append("{")
    for k in d.key:
        L.append(f"    {member_decl(d.col(k))}")
    L.append("")
    L.append("    static void fields(auto& self, auto& io)")
    L.append("    {")
    for k in d.key:
        L += column_lines(d.col(k), "        ")
    L.append("    }")
    L.append("    // f(wire column index of the row, value) for every column of the key.")
    L.append("    template <class F>")
    L.append("    void visit(F&& f) const")
    L.append("    {")
    for k in d.key:
        L.append(f"        f(std::uint16_t{{{[c.name for c in d.cols].index(k)}}}, {k});")
    L.append("    }")
    L.append(f"    friend auto operator<=>({d.cpp}Key const&, {d.cpp}Key const&) = default;")
    L.append(f"    friend bool operator==({d.cpp}Key const&, {d.cpp}Key const&) = default;")
    L.append("};")
    L.append("")
    return L


def bits_change_struct(d):
    L = [f"// A difference to {d.name}: each bit field present is replaced whole."]
    L.append(f"struct {d.cpp}Change")
    L.append("{")
    for c in d.cols:
        L.append(f"    std::optional<std::vector<std::uint8_t>> {c.name};")
    L.append("")
    L.append("    [[nodiscard]] bool empty() const noexcept")
    L.append("    {")
    L.append("        return " + " && ".join(f"!{c.name}.has_value()" for c in d.cols) + ";")
    L.append("    }")
    L.append("    static void fields(auto& self, auto& io)")
    L.append("    {")
    for c in d.cols:
        L.append(f"        wire::optional(io, self.{c.name}, [&io](auto& value) {{ wire::bits(io, value, "
                 f"{c.type.length}); }});")
    L.append("    }")
    L.append("    [[nodiscard]] int fits(std::uint8_t version) const")
    L.append("    {")
    absent = [(i, c) for i, c in enumerate(d.cols) if c.versions != 7]
    if not absent:
        L.append("        (void)version;")
    for i, c in absent:
        L.append(f"        if ((version & {c.versions}U) == 0 && {c.name}.has_value() && !{c.name}->empty())")
        L.append(f"            return {i};")
    L.append("        return -1;")
    L.append("    }")
    L.append(f"    friend bool operator==({d.cpp}Change const&, {d.cpp}Change const&) = default;")
    L.append("};")
    L.append("")
    return L


def image_member(d):
    if d.op == "bits" or (d.op == "one" and not d.key):
        return f"std::optional<{d.cpp}Row>"
    return f"std::vector<{d.cpp}Row>"


def change_member(d):
    if d.op == "bits":
        return f"{d.cpp}Change"
    if d.op == "one" and not d.key:
        return f"OneChange<{d.cpp}Row>"
    if d.op in ("rows", "items", "one"):
        return f"RowsChange<{d.cpp}Row, {d.cpp}Key, {d.max_rows}>"
    if d.op == "set":
        return f"SetChange<{d.cpp}Row, {d.max_rows}>"
    if d.op == "child_set":
        return f"ChildSetChange<{d.cpp}Row, {d.parent.cpp}Key, {d.max_rows}>"
    raise WireError(d.op)


def container(name, doc, members, kind):
    """A sparse container: one member per domain; on the wire the count of non-empty ones (u8), then each as its
    domain id (u8, increasing) and its content."""
    L = doc_lines(doc)
    L.append(f"struct {name}")
    L.append("{")
    for d, typ in members:
        L.append(f"    {typ} {d.name};")
    L.append("")
    L.append("    [[nodiscard]] bool empty() const noexcept")
    L.append("    {")
    L.append("        return " + "\n            && ".join(f"wire::is_empty({d.name})" for d, _ in members) + ";")
    L.append("    }")
    L.append("    static void fields(auto& self, auto& io)")
    L.append("    {")
    L.append("        if constexpr (wire::writing<decltype(self)>)")
    L.append("        {")
    L.append(f"            std::array<bool, {len(members)}> const present{{")
    for d, _ in members:
        L.append(f"                !wire::is_empty(self.{d.name}),")
    L.append("            };")
    L.append("            io.u8(static_cast<std::uint8_t>(std::ranges::count(present, true)));")
    for i, (d, _) in enumerate(members):
        L.append(f"            if (present[{i}])")
        L.append(f"                wire::section(io, std::uint8_t{{{d.id}}}, self.{d.name}, {d.max_rows});")
    L.append("        }")
    L.append("        else")
    L.append("        {")
    L.append("            std::uint8_t count = 0;")
    L.append(f"            io.u8(count, std::uint8_t{{0}}, std::uint8_t{{{len(members)}}});")
    L.append("            std::uint8_t previous = 0;")
    L.append("            for (std::uint8_t i = 0; i < count; ++i)")
    L.append("            {")
    L.append("                std::uint8_t id = 0;")
    L.append("                io.u8(id);")
    L.append("                io.require(id > previous); // increasing: one canonical form")
    L.append("                previous = id;")
    L.append("                switch (id)")
    L.append("                {")
    for d, _ in members:
        L.append(f"                case {d.id}:")
        L.append(f"                    wire::section(io, id, self.{d.name}, {d.max_rows});")
        L.append("                    break;")
    L.append("                default:")
    L.append("                    io.require(false); // not a domain of this container")
    L.append("                    return;")
    L.append("                }")
    L.append("            }")
    L.append("        }")
    L.append("    }")
    L.append(f"    friend bool operator==({name} const&, {name} const&) = default;")
    L.append("};")
    L.append("")
    # Its check against a version.
    L.append(f"// What a version does not allow in a {name}: a domain or a column the version")
    L.append(f"// does not have, a key twice{', a row of a parent not replaced' if kind == 'changes' else ''}"
             f"{', a required one missing' if kind == 'image' else ', a required one deleted' if kind == 'changes' else ''}.")
    arg = "rows" if kind != "changes" else "changes"
    extra = ", bool whole = true" if kind == "image" else ""
    L.append(f"[[nodiscard]] inline RowProblem check({name} const& {arg}, Expansion expansion{extra})")
    L.append("{")
    L.append("    auto const version = version_bit(expansion);")
    if kind == "image":
        for d, _ in members:
            if d.t.required:
                L.append(f"    if (whole && !{arg}.{d.name}.has_value())")
                L.append(f"        return {{RowFault::required_missing, {d.id}, -1}};")
    if kind == "changes":
        for d, _ in members:
            if d.t.required:
                L.append(f"    if ({arg}.{d.name}.op == OneOp::deleted)")
                L.append(f"        return {{RowFault::required_missing, {d.id}, -1}};")
    for d, _ in members:
        L.append(f"    if (auto const problem = detail::check_domain(std::uint8_t{{{d.id}}}, std::uint8_t{{{d.versions}}}, "
                 f"{arg}.{d.name}, version))")
        L.append("        return problem;")
    if kind != "changes":
        for d, _ in members:
            if d.parent and any(p is d.parent for p, _ in members):
                L.append(f"    if (auto const problem = detail::check_parents(std::uint8_t{{{d.id}}}, "
                         f"{arg}.{d.parent.name}, {arg}.{d.name}))")
                L.append("        return problem;")
    L.append("    return {};")
    L.append("}")
    L.append("")
    return L


def descriptor(d):
    L = [f"namespace domain_data::{d.name}", "{"]
    for c in d.cols:
        if c.enum is not None and wire_type(c) != "boolean":
            L.append(f"inline constexpr std::array<std::int64_t, {len(c.enum)}> {c.name}_values"
                     f"{{{', '.join(cpp_int(v) for v in c.enum)}}};")
    L.append(f"inline constexpr std::array<WireColumn, {len(d.cols)}> columns{{{{")
    for c in d.cols:
        w = wire_type(c)
        f = [f".name = {cpp_str(c.name)}", f".type = WireType::{w}"]
        if c.null:
            f.append(".nullable = true")
        if w in NATURAL and w != "u64":
            lo, hi = bounds(c)
            f += [f".min = {cpp_int(lo)}", f".max = {cpp_int(hi)}"]
        if w in ("text", "bits", "bytes"):
            f.append(f".max_length = {c.type.length}")
        if c.versions != 7:
            f.append(f".versions = {c.versions}")
        f.append(f".table_column = {c.index}")
        if c.enum is not None and w != "boolean":
            f.append(f".values = {c.name}_values")
        if c.d.content:
            f.append(f".content = {cpp_str(c.d.content)}")
        L.append("    {" + ", ".join(f) + "},")
    L.append("}};")
    keycols = d.parent_key if d.op == "child_set" else d.key
    if keycols:
        L.append(f"inline constexpr std::array<std::uint16_t, {len(keycols)}> key"
                 f"{{{', '.join(str(d.index(k)) for k in keycols)}}};")
    if d.scope:
        scope = [c.name for c in d.t.columns if c.name in d.scope]
        L.append(f"inline constexpr std::array<std::string_view, {len(scope)}> scope"
                 f"{{{', '.join(cpp_str(s) for s in scope)}}};")
    L.append(f"}} // namespace domain_data::{d.name}")
    fields = [f".id = {d.id}", f".name = {cpp_str(d.name)}", f".op = RowOp::{d.op}"]
    if d.t.required:
        fields.append(".required = true")
    if d.parent:
        fields.append(f".parent = {d.parent.id}")
    fields += [f".where = RowScope::{d.where}", f".versions = {d.versions}", f".max_rows = {d.max_rows}",
               f".columns = domain_data::{d.name}::columns"]
    if keycols:
        fields.append(f".key = domain_data::{d.name}::key")
    if d.scope:
        fields.append(f".scope = domain_data::{d.name}::scope")
    L.append(f"inline constexpr RowDomain {d.name}_domain{{{', '.join(fields)}}};")
    L.append("")
    return L


# ----------------------------------------------------------------------------------------------- C++: the support

SUPPORT = r'''#include <cm/link/Codec.h>
#include <cm/link/Message.h>         // TypeList
#include <cm/link/msg/Supervision.h> // Expansion

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace cm::link::msg::gen
{

// How a difference changes a domain; the image lists every row of every domain.
enum class RowOp : std::uint8_t
{
    one,       // at most one row (per character, or per parent row: then keyed by the parent): put whole, or deleted
    rows,      // rows put whole (by key) and deleted (by key)
    set,       // the character's rows of the domain replaced as a whole
    child_set, // the rows of each listed parent row replaced as a whole
    items,     // the items: put whole (created, changed, moved, received in a trade), destroyed (by durable id)
    bits,      // bit fields (bit n = the game's id n, trailing zero bytes trimmed), each replaced whole
};

enum class WireType : std::uint8_t
{
    i16,
    i32,
    i64,
    u8,
    u16,
    u32,
    u64,
    boolean,
    f64,
    text,  // UTF-8 without NUL, bounded in characters
    bytes,
    bits,  // a bit field: no trailing zero byte
};

// What the message gives instead of the scope columns of a row.
enum class RowScope : std::uint8_t
{
    character, // the character the image or the difference is about
    holder,    // the holder of the items (a character, an order...): its rows
};

struct WireColumn
{
    std::string_view name;
    WireType type = WireType::i32;
    bool nullable = false;                   // one byte 0 or 1, then the value when 1
    std::int64_t min = 0;                    // integers but u64: the range, bounds included
    std::int64_t max = 0;
    std::uint32_t max_length = 0;            // text: characters; bytes, bits: bytes
    std::uint8_t versions = 7;               // bit 0 1.12.1, bit 1 2.4.3, bit 2 3.3.5a (Expansion as a bit)
    std::uint16_t table_column = 0;          // the column's index in its table (schema/character/)
    std::span<const std::int64_t> values{};  // the values allowed (empty: any in [min, max])
    std::string_view content{};              // a reference to the game's content (the world database), opaque to the store
};

struct RowDomain
{
    std::uint8_t id = 0;                     // on the wire; also the order of application (parents first)
    std::string_view name;                   // its table
    RowOp op = RowOp::rows;
    bool required = false;                   // a character always has it: in every image, never deleted
    std::uint8_t parent = 0;                 // the parent domain's id; 0: none
    RowScope where = RowScope::character;
    std::uint8_t versions = 7;               // the versions that have this domain
    std::uint32_t max_rows = 0;              // rows of one list on the wire
    std::span<const WireColumn> columns{};
    std::span<const std::uint16_t> key{};    // wire columns of the key (child_set: of the parent's key)
    std::span<const std::string_view> scope{}; // the table's columns the message gives (not on the wire)
};

[[nodiscard]] constexpr std::uint8_t version_bit(Expansion expansion) noexcept
{
    return static_cast<std::uint8_t>(1U << static_cast<unsigned>(expansion));
}

enum class RowFault : std::uint8_t
{
    none,
    domain_not_in_version, // rows of a domain the realm's version does not have
    column_not_in_version, // a value (not NULL, not the default) in a column the version does not have
    required_missing,      // an image or a full state without a row every character has, or a difference that deletes it
    key_twice,             // two rows (or deletions) with one key in a list
    put_and_deleted,       // one key both put and deleted
    orphan,                // a child row whose parent row is not there (image), or not replaced (difference)
    state_and_changes,     // a full state with changes, or a difference with a state (msg::RowDifference)
    converted_without_state, // `converted` on a difference: only a full state answers a conversion
};

struct RowProblem
{
    RowFault fault = RowFault::none;
    std::uint8_t domain = 0;
    int column = -1;         // the wire column, for column_not_in_version
    explicit operator bool() const noexcept { return fault != RowFault::none; }
};

// The field helpers (fields() is one function for both directions: the encoder and the sizer see `self` const).
namespace wire
{
template <class Self>
inline constexpr bool writing = std::is_const_v<std::remove_reference_t<Self>>;

template <class T>
inline constexpr bool is_optional = false;
template <class T>
inline constexpr bool is_optional<std::optional<T>> = true;
template <class T>
inline constexpr bool is_vector = false;
template <class T>
inline constexpr bool is_vector<std::vector<T>> = true;

template <class Io, class V>
void i16(Io& io, V& value)
{
    if constexpr (std::is_const_v<V>)
        io.u16(static_cast<std::uint16_t>(value));
    else
    {
        std::uint16_t raw = 0;
        io.u16(raw);
        value = static_cast<std::int16_t>(raw);
    }
}

template <class Io, class V>
void f64(Io& io, V& value)
{
    if constexpr (std::is_const_v<V>)
        io.u64(std::bit_cast<std::uint64_t>(value));
    else
    {
        std::uint64_t raw = 0;
        io.u64(raw);
        value = std::bit_cast<double>(raw);
    }
    io.require(std::isfinite(value));
}

// The number of characters of valid UTF-8 (the codec has checked it).
[[nodiscard]] inline std::size_t characters(std::string_view text) noexcept
{
    std::size_t count = 0;
    for (char const ch : text)
        count += (static_cast<unsigned char>(ch) & 0xC0U) != 0x80U ? 1U : 0U;
    return count;
}

template <class Io, class V>
void text(Io& io, V& value, std::size_t max_characters)
{
    io.string(value, 4 * max_characters);
    io.require(characters(value) <= max_characters, CodecError::too_long);
}

template <class Io, class V>
void bits(Io& io, V& value, std::size_t max_bytes)
{
    io.blob(value, max_bytes);
    io.require(value.empty() || value.back() != 0); // canonical: no trailing zero byte
}

template <class Io, class V>
void bytes(Io& io, V& value, std::size_t max_bytes, std::size_t exact)
{
    if (max_bytes > 0xFFFF)
        io.blob32(value, max_bytes);
    else
        io.blob(value, max_bytes);
    io.require(exact == 0 || value.size() == exact);
}

// A nullable value: one byte 0 (absent) or 1, then the value.
template <class Io, class O, class F>
void optional(Io& io, O& field, F&& value)
{
    if constexpr (std::is_const_v<O>)
    {
        bool const present = field.has_value();
        io.boolean(present);
        if (present)
            value(*field);
    }
    else
    {
        bool present = false;
        io.boolean(present);
        if (present)
            value(field.emplace());
        else
            field.reset();
    }
}

template <class T>
[[nodiscard]] bool is_empty(T const& value) noexcept
{
    if constexpr (is_optional<T>)
        return !value.has_value();
    else
        return value.empty();
}

// One domain of a sparse container: its id, then its content (never empty: an empty domain is left out).
template <class Io, class T>
void section(Io& io, std::uint8_t id, T& value, std::size_t max_rows)
{
    if constexpr (std::is_const_v<T>)
        io.u8(id);
    if constexpr (is_optional<std::remove_const_t<T>>)
    {
        if constexpr (std::is_const_v<T>)
            io.object(*value); // NOLINT(bugprone-unchecked-optional-access): a present one only
        else
            io.object(value.emplace());
    }
    else if constexpr (is_vector<std::remove_const_t<T>>)
        io.list(value, max_rows);
    else
        io.object(value);
    io.require(!is_empty(value));
}
} // namespace wire

// --- The changes of one domain, in a difference ------------------------------------------

enum class OneOp : std::uint8_t
{
    none,
    put,     // the row, whole
    deleted, // the row is gone
};

// A domain with at most one row per character.
template <class Row>
struct OneChange
{
    OneOp op = OneOp::none;
    Row row{}; // put

    [[nodiscard]] bool empty() const noexcept { return op == OneOp::none; }
    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.op, OneOp::deleted);
        io.require(self.op != OneOp::none);
        if (self.op == OneOp::put)
            io.object(self.row);
        else if constexpr (wire::writing<decltype(self)>)
            io.require(self.row == Row{}); // canonical: no row with a deletion
    }
    friend bool operator==(OneChange const&, OneChange const&) = default;
};

// Rows put whole and rows deleted, by key (items: put, and destroyed by durable id).
template <class Row, class Key, std::size_t MaxRows>
struct RowsChange
{
    std::vector<Row> put;
    std::vector<Key> deleted;

    [[nodiscard]] bool empty() const noexcept { return put.empty() && deleted.empty(); }
    static void fields(auto& self, auto& io)
    {
        io.list(self.put, MaxRows);
        io.list(self.deleted, MaxRows);
    }
    friend bool operator==(RowsChange const&, RowsChange const&) = default;
};

// The character's rows of a domain replaced as a whole (`rows` may be empty: none left).
template <class Row, std::size_t MaxRows>
struct SetChange
{
    bool replaced = false;
    std::vector<Row> rows;

    [[nodiscard]] bool empty() const noexcept { return !replaced && rows.empty(); }
    static void fields(auto& self, auto& io)
    {
        io.boolean(self.replaced);
        io.require(self.replaced);
        io.list(self.rows, MaxRows);
    }
    friend bool operator==(SetChange const&, SetChange const&) = default;
};

// The rows of each listed parent row replaced as a whole; every row names a listed parent.
template <class Row, class ParentKey, std::size_t MaxRows>
struct ChildSetChange
{
    std::vector<ParentKey> replaced;
    std::vector<Row> rows;

    [[nodiscard]] bool empty() const noexcept { return replaced.empty() && rows.empty(); }
    static void fields(auto& self, auto& io)
    {
        io.list(self.replaced, MaxRows);
        io.list(self.rows, MaxRows);
    }
    friend bool operator==(ChildSetChange const&, ChildSetChange const&) = default;
};

// --- Checks against a version (used by the generated check()) ----------------------------------------------------

namespace detail
{
template <class T>
inline constexpr bool has_key = requires(T const& row) { row.key(); };
template <class T>
inline constexpr bool has_parent_key = requires(T const& row) { row.parent_key(); };

template <class Row>
RowProblem check_row(std::uint8_t domain, Row const& row, std::uint8_t version)
{
    if (int const column = row.fits(version); column >= 0)
        return {RowFault::column_not_in_version, domain, column};
    return {};
}

template <class Keys>
bool unique(Keys keys)
{
    std::ranges::sort(keys);
    return std::ranges::adjacent_find(keys) == keys.end();
}

template <class Row>
RowProblem check_rows(std::uint8_t domain, std::vector<Row> const& rows, std::uint8_t version)
{
    for (auto const& row : rows)
        if (auto const problem = check_row(domain, row, version))
            return problem;
    if constexpr (has_key<Row>)
    {
        std::vector<decltype(rows.front().key())> keys;
        keys.reserve(rows.size());
        for (auto const& row : rows)
            keys.push_back(row.key());
        if (!unique(std::move(keys)))
            return {RowFault::key_twice, domain, -1};
    }
    return {};
}

template <class T>
RowProblem check_domain(std::uint8_t domain, std::uint8_t versions, T const& value, std::uint8_t version)
{
    if (wire::is_empty(value))
        return {};
    if ((versions & version) == 0)
        return {RowFault::domain_not_in_version, domain, -1};
    if constexpr (wire::is_optional<T>)
        return check_row(domain, *value, version); // NOLINT(bugprone-unchecked-optional-access): not empty
    else if constexpr (wire::is_vector<T>)
        return check_rows(domain, value, version);
    else if constexpr (requires { value.put; value.deleted; })
    {
        if (auto const problem = check_rows(domain, value.put, version))
            return problem;
        if (!unique(value.deleted))
            return {RowFault::key_twice, domain, -1};
        auto deleted = value.deleted;
        std::ranges::sort(deleted);
        for (auto const& row : value.put)
            if (std::ranges::binary_search(deleted, row.key()))
                return {RowFault::put_and_deleted, domain, -1};
        return {};
    }
    else if constexpr (requires { value.op; value.row; })
        return value.op == OneOp::put ? check_row(domain, value.row, version) : RowProblem{};
    else if constexpr (requires { value.replaced.size(); })
    {
        if (auto const problem = check_rows(domain, value.rows, version))
            return problem;
        if (!unique(value.replaced))
            return {RowFault::key_twice, domain, -1};
        auto replaced = value.replaced;
        std::ranges::sort(replaced);
        for (auto const& row : value.rows)
            if (!std::ranges::binary_search(replaced, row.parent_key()))
                return {RowFault::orphan, domain, -1};
        return {};
    }
    else if constexpr (requires { value.replaced; value.rows; })
        return check_rows(domain, value.rows, version);
    else
        return check_row(domain, value, version); // a bit field change
}

// In an image: every child row names a parent row of the image.
template <class Parent, class Child>
RowProblem check_parents(std::uint8_t domain, Parent const& parents, std::vector<Child> const& children)
{
    if constexpr (has_parent_key<Child> && wire::is_vector<Parent>)
    {
        std::vector<decltype(children.front().parent_key())> keys;
        keys.reserve(parents.size());
        for (auto const& parent : parents)
            keys.push_back(parent.key());
        std::ranges::sort(keys);
        for (auto const& child : children)
            if (!std::ranges::binary_search(keys, child.parent_key()))
                return {RowFault::orphan, domain, -1};
    }
    return {};
}
} // namespace detail

} // namespace cm::link::msg::gen
'''


def header(fp, what):
    return [f"// SPDX-License-Identifier: MIT",
            f"// GENERATED by tools/schemagen/gen.py from schema/character/ (wire {fp}): do not edit.",
            *doc_lines(what),
            "#pragma once", ""]


def support_h(fp):
    return "\n".join(header(fp, "The support of a character's rows on the wire: the "
                                "descriptors of the registry, the changes of a domain, the field helpers over "
                                "the link's codec, the checks against a version."))  + SUPPORT


def rows_h(ds, fp):
    L = header(fp, "A character's rows on the wire: one "
                   "struct per table that travels in a difference, its key and its bounded codec; the "
                   "registry by version, row_domains(expansion); the image (CharacterRows), the difference "
                   "(CharacterChanges), an item with its children (ItemRows), and their checks against a version.")
    L += ['#include <cm/link/msg/gen/RowSupport.h>', "", "#include <array>", "#include <cstdint>", "#include <optional>",
          "#include <span>", "#include <string>", "#include <vector>", "", f"namespace {NAMESPACE}", "{", ""]
    L.append("// The domain ids.")
    L.append("namespace domain")
    L.append("{")
    for d in ds:
        L.append(f"inline constexpr std::uint8_t {d.name} = {d.id};")
    L.append("} // namespace domain")
    L.append("")
    for d in ds:
        if d.has_key_struct:
            L += key_struct(d)
    for d in ds:
        L += row_struct(d)
        if d.op == "bits":
            L += bits_change_struct(d)
    L.append("// --- The registry " + "-" * 74)
    L.append("")
    for d in ds:
        L += descriptor(d)
    L.append(f"inline constexpr std::array<RowDomain const*, {len(ds)}> all_row_domains{{{{")
    for d in ds:
        L.append(f"    &{d.name}_domain,")
    L.append("}};")
    L.append("")
    for v, bit in model.VERSION_BITS.items():
        sel = [d for d in ds if d.versions & bit]
        L.append(f"// {VERSION_NAME[v]}: {len(sel)} domains.")
        L.append(f"inline constexpr std::array<RowDomain const*, {len(sel)}> {EXPANSION[v]}_row_domains{{{{")
        for d in sel:
            L.append(f"    &{d.name}_domain,")
        L.append("}};")
    L.append("")
    L.append("// The domains a version uses, in the order of application (parents first on insert, children first on")
    L.append("// delete). An expansion without a registry is not played: the store refuses its leases cleanly.")
    L.append("[[nodiscard]] constexpr std::span<RowDomain const* const> row_domains(Expansion expansion) noexcept")
    L.append("{")
    L.append("    switch (expansion)")
    L.append("    {")
    for v in model.VERSION_BITS:
        L.append(f"    case Expansion::{EXPANSION[v]}:")
        L.append(f"        return {EXPANSION[v]}_row_domains;")
    L.append("    }")
    L.append("    return {};")
    L.append("}")
    L.append("")
    L.append("[[nodiscard]] constexpr RowDomain const* find_row_domain(std::uint8_t id) noexcept")
    L.append("{")
    L.append("    for (auto const* domain : all_row_domains)")
    L.append("        if (domain->id == id)")
    L.append("            return domain;")
    L.append("    return nullptr;")
    L.append("}")
    L.append("")
    L.append("// --- The containers " + "-" * 96)
    L.append("")
    items = [d for d in ds if d.op == "items"]
    item_tree = []
    if items:
        stack = [items[0]]
        while stack:
            d = stack.pop(0)
            item_tree.append(d)
            stack += d.children
        item_tree.sort(key=lambda d: d.id)
    L += container("CharacterRows",
                   "Every row of a character's domains: the image a map loads, and a full "
                   "state it writes. Only the domains with rows are on the wire.",
                   [(d, image_member(d)) for d in ds], "image")
    L += container("CharacterChanges",
                   "What changed in a character's domains since the previous write, in absolute values. "
                   "Only the domains that changed are on the wire.",
                   [(d, change_member(d)) for d in ds], "changes")
    if item_tree:
        L += container("ItemRows",
                       "Items and their children, with another holder than the character (an order's items).", [(d, image_member(d)) for d in item_tree], "items")
    L.append("// Every payload of this header, for the round trips and the fuzzer (they have no opcode).")
    payloads = []
    for d in ds:
        if d.has_key_struct:
            payloads.append(f"{d.cpp}Key")
        payloads.append(f"{d.cpp}Row")
        if d.op == "bits":
            payloads.append(f"{d.cpp}Change")
    payloads += ["CharacterRows", "CharacterChanges"] + (["ItemRows"] if item_tree else [])
    L.append("using RowPayloads = TypeList<" + ", ".join(payloads) + ">;")
    L.append("")
    L.append(f"}} // namespace {NAMESPACE}")
    L.append("")
    return "\n".join(L), item_tree


# ----------------------------------------------------------------------------------------------- test vectors (Python)

SAMPLE_TEXT = "Þrall-Été-Åsa-Ðorn-Ünïcode-Ωmega-Ølver-Ærthas"


def sample_value(c, nulls):
    """A value of a column: within its bounds, not its default when it can be, the same for the same column name in
    every table (a child names its parent row)."""
    if c.null and nulls:
        return None
    w = wire_type(c)
    h = zlib.crc32(c.name.encode())
    if w == "boolean":
        return not bool(c.default) if c.default is not None else bool(h & 1)
    if c.enum is not None:
        return c.enum[h % len(c.enum)]
    if w == "f64":
        return (-1) ** (h & 1) * ((h % 100000) + 0.25)
    if w == "text":
        return SAMPLE_TEXT[: min(c.type.length, 5 + h % 9)]
    if w in ("bits", "bytes"):
        n = c.type.exact or min(c.type.length, 3 + h % 6)
        b = bytes((h >> (8 * (i % 4)) & 0xFF) | 1 for i in range(n))
        return b
    lo, hi = bounds(c)
    if w == "u64":
        return 0x8000000000000000 | h
    if w in ("i64",):
        v = 2**40 + h
    elif w in ("i32", "u32"):
        v = 100000 + h % 1000000
    elif w in ("i16", "u16"):
        v = 100 + h % 20000
    else:
        v = 10 + h % 200
    keyish = c.fks or c.name in c.table.key or any(c.name in u for u in c.table.uniques)
    if h & 2 and lo <= -v and not keyish:
        v = -v          # a value may be negative; a key never is (a child names its parent by the same value)
    return max(lo, min(hi, v))


def encode_value(c, v):
    w = wire_type(c)
    out = bytearray()
    if c.null:
        out.append(0 if v is None else 1)
        if v is None:
            return bytes(out)
    if w == "boolean":
        out.append(1 if v else 0)
    elif w in PACK:
        out += struct.pack(PACK[w], v)
    elif w == "text":
        b = v.encode("utf-8")
        out += struct.pack("<H", len(b)) + b
    elif w in ("bits", "bytes"):
        out += struct.pack("<I" if c.type.length > 0xFFFF else "<H", len(v)) + v
    return bytes(out)


def encode_row(cols, values, raw=None):
    """The bytes of a row; raw: {column name: bytes} written as given (a refused value)."""
    out = bytearray()
    for c in cols:
        out += raw[c.name] if raw and c.name in raw else encode_value(c, values[c.name])
    return bytes(out)


def refused(d, values):
    """(column, why, bytes, error) of values the decoder must refuse."""
    out = []
    for c in d.cols:
        w = wire_type(c)
        bad = []
        if c.null:
            bad.append(("presence byte 2", bytes([2]) + encode_value(c, values[c.name])[1:] if values[c.name]
                        is not None else bytes([2]), "invalid_value"))
        pre = b"\x01" if c.null else b""
        if w == "boolean":
            bad.append(("boolean 2", pre + bytes([2]), "invalid_value"))
        elif w in ("i16", "i32", "i64", "u8", "u16", "u32"):
            lo, hi = bounds(c)
            nlo, nhi = NATURAL[w]
            if lo > nlo:
                bad.append((f"{lo - 1} below {lo}", pre + struct.pack(PACK[w], lo - 1), "invalid_value"))
            if hi < nhi:
                bad.append((f"{hi + 1} above {hi}", pre + struct.pack(PACK[w], hi + 1), "invalid_value"))
            if c.enum is not None:
                outside = next(v for v in range(max(c.enum) + 1, max(c.enum) + 10) if v not in c.enum)
                if outside <= nhi:
                    bad.append((f"{outside} not allowed", pre + struct.pack(PACK[w], outside), "invalid_value"))
        elif w == "f64":
            bad.append(("NaN", pre + struct.pack("<d", float("nan")), "invalid_value"))
            bad.append(("infinity", pre + struct.pack("<d", float("inf")), "invalid_value"))
        elif w == "text":
            n = c.type.length
            t = ("é" * (n + 1)).encode()
            bad.append((f"{n + 1} characters", pre + struct.pack("<H", len(t)) + t, "too_long"))
            bad.append(("not UTF-8", pre + struct.pack("<H", 1) + b"\xff", "invalid_text"))
            bad.append(("a NUL", pre + struct.pack("<H", 1) + b"\x00", "invalid_text"))
        elif w in ("bits", "bytes"):
            if w == "bits":
                bad.append(("a trailing zero byte", pre + struct.pack("<H", 2) + b"\x01\x00", "invalid_value"))
            n = c.type.length + 1
            if n <= 0xFFFF:
                bad.append((f"{n} bytes", pre + struct.pack("<H", n) + b"\x01" * n, "too_long"))
        for why, raw, err in bad:
            out.append((c.name, why, encode_row(d.cols, values, {c.name: raw}), err))
    for r in wire_rules(d):
        if r.kind == "same_null":
            a, b = d.col(r.a), d.col(r.b)
            vals = dict(values)
            vals[a.name] = None if vals[a.name] is not None else sample_value(a, False)
            out.append((f"{r.a}, {r.b}", f"{r.a} and {r.b}: one NULL, not the other",
                        encode_row(d.cols, vals), "invalid_value"))
    return out


def cpp_value(c, v):
    w = wire_type(c)
    if v is None:
        return "std::nullopt"
    if w == "boolean":
        return "true" if v else "false"
    if w == "f64":
        return repr(float(v))
    if w == "text":
        return cpp_str(v)
    if w in ("bits", "bytes"):
        return "std::vector<std::uint8_t>{" + ", ".join(str(x) for x in v) + "}"
    if w in ("u8", "u16", "u32"):
        return f"{CPP_TYPE[w]}{{{v}}}"
    if w == "u64":
        return f"{v}ULL"
    if w == "i16":
        return f"std::int16_t{{{v}}}"
    return cpp_int(v)


def byte_array(name, data):
    L = [f"inline constexpr std::array<std::uint8_t, {len(data)}> {name}{{{{"]
    for i in range(0, len(data), 24):
        L.append("    " + ", ".join(f"0x{x:02X}" for x in data[i:i + 24]) + ",")
    L.append("}};")
    return L


def vectors_h(ds, item_tree, fp):
    L = header(fp, "Test vectors of a character's rows, for both sides: per domain, a row, its bytes "
                   "and its key's bytes (encoded by tools/schemagen in Python, independently of the C++ codec), the "
                   "same with every nullable column absent, and bytes the decoder must refuse. Also: one image and one "
                   "difference of each version built from these rows (sample_rows, sample_changes).")
    L += ['#include <cm/link/msg/gen/CharacterRows.h>', "", "#include <array>", "#include <cstdint>",
          "#include <optional>", "#include <span>", "#include <string_view>", "#include <vector>", "",
          f"namespace {NAMESPACE}::vectors", "{", ""]
    L.append("template <class T>")
    L.append("std::optional<CodecError> decode_error(std::span<const std::uint8_t> bytes)")
    L.append("{")
    L.append("    auto const decoded = decode<T>(bytes);")
    L.append("    if (decoded)")
    L.append("        return std::nullopt;")
    L.append("    return decoded.error();")
    L.append("}")
    L.append("")
    L.append("struct RefusedVector")
    L.append("{")
    L.append("    std::string_view domain;")
    L.append("    std::string_view column;")
    L.append("    std::string_view why;")
    L.append("    CodecError expected = CodecError::invalid_value;")
    L.append("    std::optional<CodecError> (*decode)(std::span<const std::uint8_t>) = nullptr;")
    L.append("    std::span<const std::uint8_t> bytes;")
    L.append("};")
    L.append("")
    refused_list = []
    for d in ds:
        for nulls in (False, True):
            if nulls and not any(c.null for c in d.cols):
                continue
            values = {c.name: sample_value(c, nulls) for c in d.cols}
            suffix = "_nulls" if nulls else ""
            L.append(f"// {d.name}{', every nullable column absent' if nulls else ''}.")
            L.append(f"inline {d.cpp}Row {d.name}{suffix}_row(std::uint8_t version = 7)")
            L.append("{")
            L.append(f"    {d.cpp}Row row;")
            for c in d.cols:
                v = values[c.name]
                if v is None:
                    continue
                if c.versions != 7:
                    L.append(f"    if ((version & {c.versions}U) != 0)")
                    L.append(f"        row.{c.name} = {cpp_value(c, v)};")
                else:
                    L.append(f"    row.{c.name} = {cpp_value(c, v)};")
            L.append("    (void)version;")
            L.append("    return row;")
            L.append("}")
            L += byte_array(f"{d.name}{suffix}_bytes", encode_row(d.cols, values))
            if d.has_key_struct and not nulls:
                L += byte_array(f"{d.name}_key_bytes", b"".join(encode_value(d.col(k), values[k]) for k in d.key))
            if not nulls:
                for i, (col, why, data, err) in enumerate(refused(d, values)):
                    name = f"{d.name}_refused_{i}"
                    L += byte_array(name, data)
                    refused_list.append((d, col, why, err, name))
            L.append("")
    L.append(f"inline constexpr std::array<RefusedVector, {len(refused_list)}> refused_vectors{{{{")
    for d, col, why, err, name in refused_list:
        L.append(f"    {{{cpp_str(d.name)}, {cpp_str(col)}, {cpp_str(why)}, CodecError::{err}, "
                 f"&decode_error<{d.cpp}Row>, {name}}},")
    L.append("}};")
    L.append("")
    L.append("// f(domain name, row, its bytes) for every vector of a row; g(domain name, key, its bytes) for the keys.")
    L.append("template <class F, class G>")
    L.append("void for_each_vector(F&& f, G&& g)")
    L.append("{")
    for d in ds:
        L.append(f"    f(std::string_view{{{cpp_str(d.name)}}}, {d.name}_row(), std::span<const std::uint8_t>"
                 f"{{{d.name}_bytes}});")
        if any(c.null for c in d.cols):
            L.append(f"    f(std::string_view{{{cpp_str(d.name)}}}, {d.name}_nulls_row(), std::span<const "
                     f"std::uint8_t>{{{d.name}_nulls_bytes}});")
        if d.has_key_struct:
            L.append(f"    g(std::string_view{{{cpp_str(d.name)}}}, {d.name}_row().key(), std::span<const "
                     f"std::uint8_t>{{{d.name}_key_bytes}});")
    L.append("}")
    L.append("")
    # Whole images and differences of one version.
    L.append("// Every domain of a version with its sample row (columns the version lacks left at their default):")
    L.append("// an image, or a full state, that check() accepts.")
    L.append("inline CharacterRows sample_rows(Expansion expansion)")
    L.append("{")
    L.append("    auto const version = version_bit(expansion);")
    L.append("    CharacterRows rows;")
    for d in ds:
        L.append(f"    if ((version & {d.versions}U) != 0)")
        if image_member(d).startswith("std::optional"):
            L.append(f"        rows.{d.name} = {d.name}_row(version);")
        else:
            L.append(f"        rows.{d.name} = {{{d.name}_row(version)}};")
    L.append("    return rows;")
    L.append("}")
    L.append("")
    L.append("// A difference of a version that uses every operation of its domains: put, deleted, replaced.")
    L.append("inline CharacterChanges sample_changes(Expansion expansion)")
    L.append("{")
    L.append("    auto const version = version_bit(expansion);")
    L.append("    CharacterChanges changes;")
    for d in ds:
        L.append(f"    if ((version & {d.versions}U) != 0)")
        L.append("    {")
        n = d.name
        if d.op == "bits":
            for c in d.cols:
                L.append(f"        changes.{n}.{c.name} = {n}_row(version).{c.name};")
        elif d.op == "one" and not d.key:
            L.append(f"        changes.{n}.op = OneOp::put;")
            L.append(f"        changes.{n}.row = {n}_row(version);")
        elif d.op in ("rows", "items", "one"):
            L.append(f"        changes.{n}.put = {{{n}_row(version)}};")
            if d.op != "one" or d.parent is None:
                # a deleted key that is not the one put: the first key column moved by one
                k0 = d.col(d.key[0])
                w = wire_type(k0)
                L.append(f"        auto deleted = {n}_row(version).key();")
                if k0.null:
                    raise WireError(f"{n}: a nullable key column")
                lo, hi = bounds(k0)
                L.append(f"        deleted.{k0.name} = static_cast<{CPP_TYPE[w]}>(deleted.{k0.name} == "
                         f"{cpp_int(hi)} ? deleted.{k0.name} - 1 : deleted.{k0.name} + 1);")
                L.append(f"        changes.{n}.deleted = {{deleted}};")
        elif d.op == "set":
            L.append(f"        changes.{n}.replaced = true;")
            L.append(f"        changes.{n}.rows = {{{n}_row(version)}};")
        elif d.op == "child_set":
            L.append(f"        changes.{n}.replaced = {{{n}_row(version).parent_key()}};")
            L.append(f"        changes.{n}.rows = {{{n}_row(version)}};")
        L.append("    }")
    L.append("    return changes;")
    L.append("}")
    L.append("")
    if item_tree:
        L.append("// An item with each of its children (an order's items).")
        L.append("inline ItemRows sample_item_rows(Expansion expansion)")
        L.append("{")
        L.append("    auto const version = version_bit(expansion);")
        L.append("    ItemRows rows;")
        for d in item_tree:
            L.append(f"    if ((version & {d.versions}U) != 0)")
            if image_member(d).startswith("std::optional"):
                L.append(f"        rows.{d.name} = {d.name}_row(version);")
            else:
                L.append(f"        rows.{d.name} = {{{d.name}_row(version)}};")
        L.append("    return rows;")
        L.append("}")
        L.append("")
    L.append(f"}} // namespace {NAMESPACE}::vectors")
    L.append("")
    return "\n".join(L)


# ----------------------------------------------------------------------------------------------- outputs

def outputs(m):
    """{path: text}, their fingerprint computed from themselves."""
    ds = domains(m)
    text, item_tree = rows_h(ds, MARK)
    files = {GEN_DIR / "RowSupport.h": support_h(MARK), GEN_DIR / "CharacterRows.h": text,
             GEN_DIR / "RowVectors.h": vectors_h(ds, item_tree, MARK)}
    h = hashlib.sha256()
    for path in sorted(files):
        h.update(path.name.encode() + b"\0" + files[path].encode() + b"\0")
    fingerprint = "sha256:" + h.hexdigest()[:16]
    return {path: text.replace(MARK, fingerprint) for path, text in files.items()}
