# SPDX-License-Identifier: MIT
"""The wire output (rowgen.py): the domains it derives from the description, the bytes of its reference encoder
written out by hand, and what it refuses to put on the wire. The C++ side checks the same bytes
(src/common/link/tests/RowTests.cpp, from the generated RowVectors.h).

Usage: python3 -I tools/schemagen/test_rowgen.py
"""
import pathlib
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import model          # noqa: E402
import rowgen         # noqa: E402
from dsl import *     # noqa: E402,F401,F403

OWNER = dict(ref=ref("character_identity", "character_id"), on_delete=CASCADE)
FAILED = []


def check(label, condition, detail=""):
    if condition:
        print(f"ok   {label}")
    else:
        FAILED.append(label)
        print(f"FAIL {label} {detail}")


def base():
    table("item_holder", writer=STORE,
          cols=[col("holder_kind", I16), col("holder_id", I64), col("realm_id", REALM)],
          key=["holder_kind", "holder_id"], uniques=[["holder_kind", "holder_id", "realm_id"]])
    table("character_identity", writer=STORE, cols=[col("character_id", CHARACTER_ID)], key=["character_id"])


def domains_of(declare):
    return rowgen.domains(model.load_from(lambda: (base(), declare())))


def refused(label, declare, expected):
    try:
        domains_of(declare)
    except model.DescriptionError as e:
        check(f"refused: {label}", expected in str(e), f"(another reason: {e})")
        return
    check(f"refused: {label}", False, "(accepted)")


def main():
    # --- The domains of the real description: what travels (schema/character/).
    ds = rowgen.domains(model.load())
    by = {d.name: d for d in ds}
    check("the rows every character has come first", [d.name for d in ds if d.t.required]
          == [d.name for d in ds][:3] == ["character_place", "character_progress", "character_sheet"])
    check("the ids follow the order of application", [d.id for d in ds] == list(range(1, len(ds) + 1)))
    check("parents before children", all(d.parent is None or d.parent.id < d.id for d in ds))
    check("the progress carries no column the store writes",
          "logout_at" not in [c.name for c in by["character_progress"].cols])
    check("a domain row does not repeat the character",
          all("character_id" not in [c.name for c in d.cols] for d in ds))
    check("an item row does not repeat its holder",
          {"holder_kind", "holder_id", "realm_id"} == by["item"].scope and by["item"].where == "holder")
    check("the items are keyed by their durable id", by["item"].op == "items" and by["item"].key == ["item_id"])
    check("a pet's children name the pet", by["pet_spell"].parent_key == ["pet_id"]
          and by["pet_aura_effect"].parent_key == ["pet_id", "aura_index"])
    check("operations", (by["character_spell"].op, by["character_aura"].op, by["character_aura_effect"].op,
                         by["character_bits"].op, by["character_corpse"].op, by["item_gift"].op)
          == ("rows", "set", "child_set", "bits", "one", "one"))
    check("versions", by["character_achievement"].versions == 4 and by["character_honor_kill"].versions == 1)
    check("no domain the map does not write", all(d.t.travels for d in ds))

    # --- The reference encoder, byte by byte.
    spell = by["character_spell"]
    check("character_spell (133, active, not disabled)",
          rowgen.encode_row(spell.cols, {"spell_id": 133, "active": True, "disabled": False})
          == bytes([0x85, 0, 0, 0, 1, 0]))
    quest = by["character_quest"]
    check("character_quest: a NULL is one byte 0, a value one byte 1 then the value",
          rowgen.encode_row(quest.cols, {"quest_id": -2, "status": 1, "explored": False, "timer_remaining_s": None})
          == struct.pack("<ihB", -2, 1, 0) + b"\x00"
          and rowgen.encode_row(quest.cols, {"quest_id": 7, "status": 1, "explored": True, "timer_remaining_s": 90})
          == struct.pack("<ihB", 7, 1, 1) + b"\x01" + struct.pack("<q", 90))
    pet = by["pet_declined_name"]
    text = "Éclair"
    check("a text: u16 byte length, then UTF-8",
          rowgen.encode_value(pet.col("genitive"), text) == struct.pack("<H", 7) + text.encode())
    bits = by["character_bits"]
    check("a bit field: u16 length, then the bytes",
          rowgen.encode_value(bits.col("explored_areas"), b"\x05\x80") == b"\x02\x00\x05\x80")
    aura = by["character_aura"]
    check("a wire GUID keeps its 64 bits", rowgen.encode_value(aura.col("caster_guid"), 0xF130000000001234)
          == struct.pack("<Q", 0xF130000000001234))
    check("a 3.3.5a column is at its default in 1.12.1", rowgen.default_value(by["character_corpse"].col("phase_mask")) == 1
          and rowgen.default_value(by["item"].col("played_time_s")) is None)
    check("bounds come from the description", rowgen.bounds(by["character_progress"].col("level")) == (1, 255)
          and rowgen.bounds(by["character_corpse"].col("phase_mask")) == (0, 2**32 - 1))
    for d in ds:
        values = {c.name: rowgen.sample_value(c, False) for c in d.cols}
        for column, why, data, error in rowgen.refused(d, values):
            if len(data) < 1:
                check(f"refused vector {d.name}.{column}", False, why)

    # --- What the wire refuses to carry.
    refused("a column named as a C++ keyword", lambda: table(
        "character_thing", writer=MAP, diff=ROWS,
        cols=[col("character_id", CHARACTER_ID, **OWNER), col("new", I32)], key=["character_id", "new"]),
        "C++ keyword")
    refused("an ITEMS domain without its durable id", lambda: table(
        "item", writer=MAP_OR_STORE, diff=ITEMS,
        cols=[col("holder_kind", I16), col("holder_id", I64), col("realm_id", REALM), col("slot", I16)],
        key=["holder_kind", "holder_id", "realm_id", "slot"],
        refs=[fk(["holder_kind", "holder_id", "realm_id"], "item_holder")]), "durable id")
    if FAILED:
        print(f"{len(FAILED)} failed: {', '.join(FAILED)}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
