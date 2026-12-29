# SPDX-License-Identifier: MIT
"""What travels: the items and their children, a character's in its differences."""
from dsl import *

# One row per durable item, in one place only.
table("item", max_rows=4096, writer=MAP_OR_STORE, diff=ITEMS,
      doc="Where an item is: for a character, container = 0 for its own slots (equipment, backpack, bank, keyring...), else the "
          "durable id of the bag that holds the item, and slot = the slot in it; for a mail, 0 and the attachment index; for a "
          "guild bank, the tab and the slot; auction: 0. Moving a bag rewrites nothing of its contents. The bag is an item of "
          "the same holder, in its own slots: the store checks it. An item row is deleted only when the item is destroyed.",
      cols=[col("holder_kind", I16),
            col("holder_id", I64, doc="a character's items: its id"),
            col("realm_id", REALM),
            col("container", I64,
                doc="0, a bag's item_id, or a tab; negative only inside a move"),
            col("slot", I16),
            col("item_id", I64, min=1, max=9223372036854775806, unique=True,
                doc="durable, 64 bits, never reused"),
            col("entry", I32, content="item_template"),
            col("stack_count", I32, min=1),
            col("flags", I64, default=0, doc="soulbound, wrapped...: the game's bits"),
            col("durability", I32, default=0),
            col("random_property", I32, default=0, content="item_random_properties", doc="negative: a suffix"),
            col("suffix_factor", I32, default=0),
            col("creator_id", I32, null=True),
            col("gift_creator_id", I32, null=True),
            col("text_id", I64, null=True),
            col("duration_s", DURATION_S, null=True, doc="remaining, for items that expire"),
            col("played_time_s", DURATION_S, null=True, versions="w", doc="refunds")],
      key=["holder_kind", "holder_id", "realm_id", "container", "slot"],
      refs=[fk(["holder_kind", "holder_id", "realm_id"], "item_holder")])

ITEM = dict(ref=ref("item", "item_id"), on_delete=CASCADE)

table("item_enchantment", max_rows=16384, writer=AS_PARENT, diff=SET, parent="item",
      doc="The non-zero enchantment slots of an item (permanent, temporary, sockets, bonus, random properties).",
      cols=[col("item_id", I64, **ITEM),
            col("enchant_slot", I16, min=0),
            col("enchantment_id", I32, content="spell_item_enchantment"),
            col("duration_ms", DURATION_MS, default=0),
            col("charges", I32, default=0)],
      key=["item_id", "enchant_slot"])

table("item_spell_charge", max_rows=8192, writer=AS_PARENT, diff=SET, parent="item",
      doc="Spell charges left (only the items that have charges).",
      cols=[col("item_id", I64, **ITEM),
            col("spell_index", I16, min=0),
            col("charges", I32)],
      key=["item_id", "spell_index"])

table("item_gift", max_rows=4096, writer=AS_PARENT, diff=ONE, parent="item",
      doc="A wrapped item: what it was before wrapping.",
      cols=[col("item_id", I64, **ITEM),
            col("original_entry", I32, content="item_template"),
            col("original_flags", I64)],
      key=["item_id"])

table("item_loot", max_rows=4096, writer=AS_PARENT, diff=SET, parent="item",
      doc="What is left in an opened container (a clam, a lockbox) not yet emptied. entry 0 = money.",
      cols=[col("item_id", I64, **ITEM),
            col("loot_index", I16),
            col("entry", I32, content="item_template"),
            col("stack_count", I32),
            col("random_property", I32, default=0, content="item_random_properties"),
            col("suffix_factor", I32, default=0)],
      key=["item_id", "loot_index"])
