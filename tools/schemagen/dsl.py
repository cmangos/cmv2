# SPDX-License-Identifier: MIT
"""The vocabulary of the description (schema/): data, no logic.

A description says, once, what a table that travels in a character's differences is: its columns and their types, its key,
who writes it, how a difference applies to it. The generator (gen.py) makes the C++ rows and codecs of the link from it.
The tables of the databases themselves are described in C++ (src/vault/db): a test compares the two.

    from dsl import *

    table("character_spell", writer=MAP, diff=ROWS, versions="v t w",
          doc="Known spells.",
          cols=[col("character_id", CHARACTER_ID, ref=CHARACTER, on_delete=CASCADE),
                col("spell_id", I32, content="spell"),
                col("active", BOOL, default=1)],
          key=["character_id", "spell_id"])

Types: a kind of value and its range, which the decoder checks.
  I16 I32 I64          signed integers
  U8 U16 U32           the game's unsigned values
  U64                  a 64-bit value kept as it is (a GUID), without a range
  BOOL, F64            0 or 1; finite only
  TIME                 Unix seconds (UTC); DURATION_S, DURATION_MS
  REALM                1..255 (one byte of the realm list)
  TEXT(n)              n characters, valid UTF-8 without NUL
  BYTES(max, exact)    bytes
  BITS(max)            a bit field: bit n = the game's id n, trailing zero bytes trimmed
Column options: null, default, min / max (narrow the type's range), enum (allowed values), unique, ref + on_delete, content
(a reference to the game's content), versions, writer (a column written by another writer than its table's), doc.
Table options: writer, diff (ONE, ROWS, SET, ITEMS), required (ONE: a character always has it), parent (the parent domain),
versions ("v t w": 1.12.1, 2.4.3, 3.3.5a), key, uniques, refs (fk), rules (same_null), max_rows, doc.
"""

# ----------------------------------------------------------------------------------------------- writers, operations

MAP = "map"                # the map that holds the character, in its differences
STORE = "store"            # the store alone: such a table, or column, does not travel
MAP_OR_STORE = "map+store" # the item table: the map for a character's items, the store for the other holders
AS_PARENT = "parent"       # as the parent row (an item's enchantments, a quest's objectives...)
WRITERS = (MAP, STORE, MAP_OR_STORE, AS_PARENT)

ONE = "one"        # one row per character: written whole
ROWS = "rows"      # rows written and deleted by key
SET = "set"        # the character's rows replaced as a whole
ITEMS = "items"    # the items: an item is deleted only when it is destroyed
DIFF_OPS = (ONE, ROWS, SET, ITEMS)

CASCADE = "CASCADE"


# ----------------------------------------------------------------------------------------------- types

class Type:
    def __init__(self, name, kind, lo=None, hi=None, length=None, exact=None, bits=False, raw=False, enum=None):
        self.name, self.kind = name, kind      # kind: int, real, text, bytes
        self.lo, self.hi, self.length, self.exact = lo, hi, length, exact
        self.bits, self.raw, self.enum = bits, raw, enum      # raw: any 64 bits

    def __repr__(self):
        return self.name


RANGE = {16: (-2**15, 2**15 - 1), 32: (-2**31, 2**31 - 1), 64: (-2**63, 2**63 - 1)}

I16 = Type("I16", "int", *RANGE[16])
I32 = Type("I32", "int", *RANGE[32])
I64 = Type("I64", "int", *RANGE[64])
U8 = Type("U8", "int", 0, 2**8 - 1)
U16 = Type("U16", "int", 0, 2**16 - 1)
U32 = Type("U32", "int", 0, 2**32 - 1)
U64 = Type("U64", "int", *RANGE[64], raw=True)
BOOL = Type("BOOL", "int", 0, 1, enum=(0, 1))
F64 = Type("F64", "real")
TIME = Type("TIME", "int", *RANGE[64])
DURATION_S = Type("DURATION_S", "int", *RANGE[64])
DURATION_MS = Type("DURATION_MS", "int", *RANGE[64])
REALM = Type("REALM", "int", 1, 255)
CHARACTER_ID = Type("CHARACTER_ID", "int", 1, 2**31 - 1)


def TEXT(n):
    return Type(f"TEXT({n})", "text", length=n)


def BYTES(max_bytes=2**24 - 1, exact=False):
    return Type(f"BYTES({max_bytes}{', exact' if exact else ''})", "bytes", length=max_bytes,
                exact=max_bytes if exact else None)


def BITS(max_bytes):
    return Type(f"BITS({max_bytes})", "bytes", length=max_bytes, bits=True)


# ----------------------------------------------------------------------------------------------- columns, keys, rules

class Ref:
    def __init__(self, table, cols):
        self.table = table
        self.cols = [cols] if isinstance(cols, str) else list(cols)


def ref(table, cols):
    return Ref(table, cols)


class Col:
    def __init__(self, name, type, null=False, default=None, min=None, max=None, enum=None, unique=False, ref=None,
                 on_delete=None, content=None, versions=None, writer=None, doc=None):
        self.name, self.type, self.null, self.default = name, type, null, default
        if enum is not None and not isinstance(enum, (tuple, list)):
            enum = (enum,)              # one allowed value: enum=1
        self.min, self.max, self.enum, self.unique = min, max, enum, unique
        self.ref, self.on_delete, self.content = ref, on_delete, content
        self.versions, self.writer, self.doc = versions, writer, doc


def col(name, type, **options):
    return Col(name, type, **options)


class Fk:
    def __init__(self, cols, table, pcols=None, on_delete=None):
        self.cols = [cols] if isinstance(cols, str) else list(cols)
        self.table = table
        self.pcols = self.cols if pcols is None else ([pcols] if isinstance(pcols, str) else list(pcols))
        self.on_delete = on_delete


def fk(cols, table, pcols=None, on_delete=None):
    return Fk(cols, table, pcols, on_delete)


class Rule:
    """A rule over two columns of a row, which the decoder checks."""

    def __init__(self, kind, a, b):
        self.kind, self.a, self.b = kind, a, b


def same_null(a, b):
    return Rule("same_null", a, b)             # both there, or neither


# ----------------------------------------------------------------------------------------------- tables

class Table:
    def __init__(self, name, writer, cols, key, diff=None, required=False, versions="v t w", parent=None, max_rows=None,
                 doc="", uniques=(), refs=(), rules=()):
        self.name, self.writer, self.cols, self.key = name, writer, list(cols), list(key)
        self.diff, self.required, self.versions, self.parent = diff, required, versions, parent
        self.max_rows, self.doc = max_rows, doc
        self.uniques = [list(u) for u in uniques]
        self.fks = list(refs)
        self.rules = list(rules)


TABLES = []


def table(name, writer, cols, key, **options):
    t = Table(name, writer, cols, key, **options)
    TABLES.append(t)
    return t
