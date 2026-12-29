# SPDX-License-Identifier: MIT
"""Loads the description (schema/character/), resolves it and checks its rules before anything is generated.

What a description may not do (each rule is a refusal of the generator, with the table and the reason):
  - a foreign key whose two sides differ in type, or whose target is not exactly the key or a unique of the parent; a cycle
    between tables;
  - a table written by a map's differences with a foreign key to anything but the character, its items' holder or its parent
    domain, or whose rows do not go with it: nothing of such a table may refuse a legitimate write;
  - a ROWS domain with a unique that is not inside its key: two rows exchanging the value would be refused one after the
    other; such a domain is replaced as a set.
"""
import pathlib
import runpy
import sys

import dsl

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCHEMA = ROOT / "schema" / "character"
FILES = ["holders.py", "sheet.py", "character.py", "items.py", "pets.py"]   # in the order of the domains
CHARACTER = "character_identity"        # what every domain of a character belongs to; written by the store alone
HOLDER = "item_holder"

VERSION_BITS = {"v": 1, "t": 2, "w": 4}


class DescriptionError(Exception):
    pass


def versions_mask(text):
    mask = 0
    for part in text.split():
        if part not in VERSION_BITS:
            raise DescriptionError(f"unknown version {part!r} (v, t, w)")
        mask |= VERSION_BITS[part]
    return mask


# ----------------------------------------------------------------------------------------------- loading

def load():
    def declare():
        tools = str(pathlib.Path(__file__).resolve().parent)
        if tools not in sys.path:
            sys.path.insert(0, tools)
        for f in FILES:
            runpy.run_path(str(SCHEMA / f), run_name="schema")
    return load_from(declare)


def load_from(declare):
    dsl.TABLES.clear()
    declare()
    return Model(list(dsl.TABLES))


# ----------------------------------------------------------------------------------------------- resolved model

class Column:
    def __init__(self, table, index, c):
        self.table, self.index, self.d = table, index, c
        self.name, self.type, self.null, self.default = c.name, c.type, c.null, c.default
        lo, hi = c.type.lo, c.type.hi
        if c.min is not None:
            lo = c.min if lo is None else max(lo, c.min)
        if c.max is not None:
            hi = c.max if hi is None else min(hi, c.max)
        self.lo, self.hi = lo, hi
        self.enum = tuple(c.enum) if c.enum is not None else (tuple(c.type.enum) if c.type.enum else None)
        self.versions = versions_mask(c.versions) if c.versions else table.versions
        self.writer = c.writer or table.writer
        self.wire = table.travels and self.writer == table.writer
        self.fks = []           # the foreign keys this column is part of


class ForeignKey:
    def __init__(self, table, d):
        self.table = table
        self.cols, self.parent, self.pcols, self.on_delete = d.cols, d.table, d.pcols, d.on_delete


class Table:
    def __init__(self, d):
        self.d = d
        self.name, self.writer, self.diff, self.parent = d.name, d.writer, d.diff, d.parent
        self.required, self.doc, self.max_rows, self.rules = d.required, d.doc, d.max_rows, d.rules
        self.versions = versions_mask(d.versions)
        self.travels = d.writer != dsl.STORE
        self.columns = []
        self.by_name = {}
        for i, c in enumerate(d.cols):
            if c.name in self.by_name:
                raise DescriptionError(f"{self.name}: column {c.name} twice")
            column = Column(self, i, c)
            self.columns.append(column)
            self.by_name[c.name] = column
        self.key = list(d.key)
        self.uniques = [list(u) for u in d.uniques] + [[c.name] for c in d.cols if c.unique]
        fks = [dsl.Fk([c.name], c.ref.table, c.ref.cols, c.on_delete) for c in d.cols if c.ref]
        self.fks = [ForeignKey(self, f) for f in fks + d.fks]

    def col(self, name):
        if name not in self.by_name:
            raise DescriptionError(f"{self.name}: unknown column {name}")
        return self.by_name[name]


class Model:
    def __init__(self, declared):
        self.by_name = {}
        tables = []
        for d in declared:
            if d.name in self.by_name:
                raise DescriptionError(f"table {d.name} twice")
            if d.writer not in dsl.WRITERS:
                raise DescriptionError(f"{d.name}: unknown writer {d.writer}")
            t = Table(d)
            self.by_name[t.name] = t
            tables.append(t)
        for t in tables:
            check_table(t)
        self.tables = in_order(tables)
        for t in self.tables:
            check_keys(self, t)
            if t.travels:
                check_writer(self, t)

    def table(self, name):
        if name not in self.by_name:
            raise DescriptionError(f"unknown table {name}")
        return self.by_name[name]


def check_table(t):
    if not t.key:
        raise DescriptionError(f"{t.name}: no key")
    for names in [t.key] + t.uniques:
        for name in names:
            if t.col(name).type.kind == "bytes":
                raise DescriptionError(f"{t.name}: bytes in a key ({name})")
    for name in t.key:
        if t.col(name).null:
            raise DescriptionError(f"{t.name}: key column {name} may be absent")
    for key in t.fks:
        for name in key.cols:
            t.col(name).fks.append(key)
    for r in t.rules:
        t.col(r.a), t.col(r.b)
    if t.diff and t.diff not in dsl.DIFF_OPS:
        raise DescriptionError(f"{t.name}: unknown diff {t.diff}")
    if t.required and (t.diff != dsl.ONE or t.parent):
        raise DescriptionError(f"{t.name}: only the one row of a character can be required")


def in_order(tables):
    """The declared order, a table moved after the ones it references."""
    done, out = set(), []
    pending = list(tables)
    while pending:
        for i, t in enumerate(pending):
            if all(key.parent in done or key.parent == t.name for key in t.fks):
                out.append(t)
                done.add(t.name)
                del pending[i]
                break
        else:
            raise DescriptionError("foreign keys in a cycle: " + ", ".join(t.name for t in pending))
    return out


def check_keys(model, t):
    for key in t.fks:
        p = model.table(key.parent)
        if key.pcols != p.key and key.pcols not in p.uniques:
            raise DescriptionError(f"{t.name}: foreign key to {p.name} ({', '.join(key.pcols)}) which is not exactly its "
                                   "key or a unique")
        for c, pc in zip(key.cols, key.pcols, strict=True):
            if t.col(c).type is not p.col(pc).type:
                raise DescriptionError(f"{t.name}.{c} {t.col(c).type} -> {p.name}.{pc} {p.col(pc).type}: types differ")


def check_writer(model, t):
    if t.writer == dsl.AS_PARENT and not t.parent:
        raise DescriptionError(f"{t.name}: written as its parent, but no parent")
    if t.parent and not any(key.parent == t.parent for key in t.fks):
        raise DescriptionError(f"{t.name}: parent {t.parent} without a foreign key to it")
    if not t.diff:
        raise DescriptionError(f"{t.name}: written by the map, but no diff operation")
    for key in t.fks:
        if key.parent not in {CHARACTER, HOLDER, t.parent}:
            raise DescriptionError(f"{t.name}: written by the map, with a foreign key to {key.parent} (only the character, "
                                   "its items' holder or the parent domain)")
        if key.parent != HOLDER and not key.on_delete:
            raise DescriptionError(f"{t.name}: a row of a domain must go with its character or parent (CASCADE)")
    if t.diff == dsl.ROWS:
        for unique in t.uniques:
            if not set(unique) <= set(t.key):
                raise DescriptionError(f"{t.name}: ROWS domain with a unique ({', '.join(unique)}) outside its key: make it "
                                       "a SET")
