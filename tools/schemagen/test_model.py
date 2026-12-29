# SPDX-License-Identifier: MIT
"""What the generator refuses: each case is a small description that must be refused, with the reason expected.

Usage: python3 -I tools/schemagen/test_model.py
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import model          # noqa: E402
from dsl import *     # noqa: E402,F401,F403

OWNER = dict(ref=ref("character_identity", "character_id"), on_delete=CASCADE)


def base():
    table("item_holder", writer=STORE,
          cols=[col("holder_kind", I16), col("holder_id", I64), col("realm_id", REALM)],
          key=["holder_kind", "holder_id"], uniques=[["holder_kind", "holder_id", "realm_id"]])
    table("character_identity", writer=STORE, cols=[col("character_id", CHARACTER_ID), col("level", I16)],
          key=["character_id"])


def load(declare):
    return model.load_from(lambda: (base(), declare()))


def refused(label, declare, expected):
    try:
        load(declare)
    except model.DescriptionError as e:
        if expected not in str(e):
            raise SystemExit(f"FAIL {label}: refused for another reason: {e}")
        print(f"ok   refused: {label} ({e})")
        return
    raise SystemExit(f"FAIL accepted: {label}")


def accepted(label, declare):
    try:
        load(declare)
    except model.DescriptionError as e:
        raise SystemExit(f"FAIL refused: {label} ({e})")
    print(f"ok   accepted: {label}")


def main():
    accepted("a domain of the map whose keys name the character", lambda: table(
        "character_spell", writer=MAP, diff=ROWS,
        cols=[col("character_id", CHARACTER_ID, **OWNER), col("spell_id", I32)], key=["character_id", "spell_id"]))
    refused("a domain of the map with a key to a table of another writer", lambda: (
        table("guild", writer=STORE, cols=[col("guild_id", I64)], key=["guild_id"]),
        table("character_thing", writer=MAP, diff=ROWS,
              cols=[col("character_id", CHARACTER_ID, **OWNER), col("guild_id", I64, ref=ref("guild", "guild_id"))],
              key=["character_id", "guild_id"])), "only the character")
    refused("a domain of the map whose rows do not go with the character", lambda: table(
        "character_thing", writer=MAP, diff=ROWS,
        cols=[col("character_id", CHARACTER_ID, ref=ref("character_identity", "character_id")), col("n", I32)],
        key=["character_id", "n"]), "CASCADE")
    refused("a ROWS domain with a unique outside its key", lambda: table(
        "character_set", writer=MAP, diff=ROWS,
        cols=[col("character_id", CHARACTER_ID, **OWNER), col("set_index", I16), col("set_id", I64, unique=True)],
        key=["character_id", "set_index"]), "make it a SET")
    accepted("the same domain replaced as a set", lambda: table(
        "character_set", writer=MAP, diff=SET,
        cols=[col("character_id", CHARACTER_ID, **OWNER), col("set_index", I16), col("set_id", I64, unique=True)],
        key=["character_id", "set_index"]))
    refused("a table the map writes without a diff operation", lambda: table(
        "character_thing", writer=MAP, cols=[col("character_id", CHARACTER_ID, **OWNER)], key=["character_id"]), "no diff")
    refused("rows that would be required", lambda: table(
        "character_thing", writer=MAP, diff=ROWS, required=True,
        cols=[col("character_id", CHARACTER_ID, **OWNER), col("n", I32)], key=["character_id", "n"]), "can be required")
    refused("a key between two types", lambda: table(
        "thing", writer=STORE, cols=[col("character_id", I64, **OWNER)], key=["character_id"]), "types differ")
    refused("a key to columns that are not a key of the parent", lambda: table(
        "thing", writer=STORE, cols=[col("thing_id", I64), col("level", I16, ref=ref("character_identity", "level"))],
        key=["thing_id"]), "not exactly")
    refused("bytes in a key", lambda: table(
        "thing", writer=STORE, cols=[col("thing_id", BYTES(16))], key=["thing_id"]), "in a key")
    refused("a cycle of keys", lambda: (
        table("a", writer=STORE, cols=[col("a_id", I64), col("b_id", I64, ref=ref("b", "b_id"))], key=["a_id"]),
        table("b", writer=STORE, cols=[col("b_id", I64), col("a_id", I64, ref=ref("a", "a_id"))], key=["b_id"])), "cycle")


if __name__ == "__main__":
    main()
