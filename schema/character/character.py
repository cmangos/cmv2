# SPDX-License-Identifier: MIT
"""What travels: the domains of a character that its map writes in its differences, beside the sheet (sheet.py).

Their foreign keys name only the character, or a parent row of the same difference: nothing of them may refuse a legitimate
write. A column that a version does not have (versions=...) is absent, or 0, for that version.
"""
from dsl import *

CHARACTER = ref("character_identity", "character_id")
OWNER = dict(ref=CHARACTER, on_delete=CASCADE)   # a row of the character's, gone with it

table("character_outfit", max_rows=64, writer=MAP, diff=ROWS,
      doc="What the character screen shows of the equipment (the display ids are the game's: the map writes them).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("equip_slot", I16, min=0, doc="the game's equipment slot"),
            col("display_id", I32),
            col("inventory_type", I16),
            col("enchant_visual", I32, default=0)],
      key=["character_id", "equip_slot"])

table("character_bits", writer=MAP, diff=ONE,
      doc="The bit fields of the character, compact on purpose (a row per bit would be too many rows). "
          "Format, the same for every field and every version: bit n = the game's identifier n (byte n / 8, bit n "
          "mod 8, least significant first: the client's array of 32-bit words read in little-endian order), trailing "
          "zero bytes trimmed, any length (the map pads or cuts to its client's size). Not searchable in SQL: an "
          "administration tool decodes them.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("explored_areas", BITS(8192), doc="bit n = the area's explore number n (AreaTable)"),
            col("known_titles", BITS(8192), doc="bit n = title n (CharTitles; t w, empty in v)")],
      key=["character_id"])

# ---------------------------------------------------------------------------------------------------------------------
# Quests [map]
# ---------------------------------------------------------------------------------------------------------------------

table("character_quest_done", max_rows=16384, writer=MAP, diff=ROWS,
      doc="Finished quests, one row each, kept forever (about 1 200 for a level 70).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("quest_id", I32, content="quest")],
      key=["character_id", "quest_id"])

table("character_quest", max_rows=64, writer=MAP, diff=ROWS,
      doc="The quest log (its size is the game's: 20 or 25).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("quest_id", I32, content="quest"),
            col("status", I16, doc="none, complete, incomplete, failed"),
            col("explored", BOOL, default=0),
            col("timer_remaining_s", DURATION_S, null=True, doc="timed quests")],
      key=["character_id", "quest_id"])

table("character_quest_objective", max_rows=512, writer=MAP, diff=SET, parent="character_quest",
      doc="The counters of a quest's objectives, non-zero only (4 creature counters and 4 or 6 item counters "
          "in the client). objective_index: the objective's rank in the quest (creatures and objects first, then "
          "items); a version with more objectives needs no migration.",
      cols=[col("character_id", CHARACTER_ID),
            col("quest_id", I32),
            col("objective_index", I16, min=0),
            col("counter", I32)],
      key=["character_id", "quest_id", "objective_index"],
      refs=[fk(["character_id", "quest_id"], "character_quest", on_delete=CASCADE)])

table("character_quest_periodic", max_rows=256, writer=MAP, diff=ROWS,
      doc="Daily, weekly and monthly quests done. No mass reset: a row done before the realm's last reset of its "
          "period (realm_schedule) counts as not done, and the map deletes it in a difference (the "
          "store never rewrites a character in play).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("quest_id", I32, content="quest"),
            col("period_kind", I16, enum=(1, 2, 3), doc="ours: daily, weekly, monthly"),
            col("done_at", TIME)],
      key=["character_id", "quest_id"])

# ---------------------------------------------------------------------------------------------------------------------
# Spells, talents, glyphs, cooldowns, auras [map]
# ---------------------------------------------------------------------------------------------------------------------

table("character_spell", max_rows=8192, writer=MAP, diff=ROWS,
      doc="Known spells.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("spell_id", I32, content="spell"),
            col("active", BOOL, default=1),
            col("disabled", BOOL, default=0)],
      key=["character_id", "spell_id"])

table("character_talent", max_rows=512, writer=MAP, diff=ROWS,
      doc="Talents by specialisation. A talent is kept in one place only.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("spec", I16, default=0, min=0),
            col("talent_id", I32, content="talent"),
            col("talent_rank", I16, min=0)],
      key=["character_id", "spec", "talent_id"])

table("character_glyph", max_rows=32, writer=MAP, diff=ROWS, versions="w",
      doc="Glyphs by specialisation.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("spec", I16, min=0),
            col("glyph_slot", I16, min=0),
            col("glyph_id", I32, content="glyph_property")],
      key=["character_id", "spec", "glyph_slot"])

table("character_spell_cooldown", max_rows=1024, writer=MAP, diff=SET,
      doc="Durations are what the map sent (a time remaining, never an instant between "
          "processes); saved_at is the store's clock, so that the map can count the time spent offline if its "
          "rule says so.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("spell_id", I32, content="spell"),
            col("item_entry", I32, default=0, content="item_template"),
            col("category_id", I32, default=0),
            col("remaining_ms", DURATION_MS),
            col("category_remaining_ms", DURATION_MS, default=0),
            col("saved_at", TIME)],
      key=["character_id", "spell_id"])

table("character_aura", max_rows=256, writer=MAP, diff=SET,
      doc="Auras kept over a logout, in the order the map gives them. caster_guid is the wire GUID (a player's or a "
          "creature's): kept as it is by the store. Their effects are rows, in "
          "character_aura_effect.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("aura_index", I16),
            col("spell_id", I32, content="spell"),
            col("caster_guid", U64),
            col("item_id", I64, null=True),
            col("stack_count", I16, default=1),
            col("charges", I16, default=0),
            col("max_duration_ms", DURATION_MS),
            col("remaining_ms", DURATION_MS)],
      key=["character_id", "aura_index"])

table("character_aura_effect", max_rows=1024, writer=MAP, diff=SET, parent="character_aura",
      doc="One row per effect the aura applies.",
      cols=[col("character_id", CHARACTER_ID),
            col("aura_index", I16),
            col("effect_index", I16, min=0),
            col("base_points", I32, default=0),
            col("periodic_time_ms", I32, default=0)],
      key=["character_id", "aura_index", "effect_index"],
      refs=[fk(["character_id", "aura_index"], "character_aura", on_delete=CASCADE)])

# ---------------------------------------------------------------------------------------------------------------------
# Skills, reputations, action bars, taxis, currencies [map]
# ---------------------------------------------------------------------------------------------------------------------

table("character_skill", max_rows=512, writer=MAP, diff=ROWS,
      doc="Skills and their values.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("skill_id", I32, content="skill_line"),
            col("skill_value", I32),
            col("skill_max", I32)],
      key=["character_id", "skill_id"])

table("character_skill_forgotten", max_rows=256, writer=MAP, diff=ROWS, versions="v",
      doc="The value remembered after a skill was unlearned, given back if it is learned again.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("skill_id", I32, content="skill_line"),
            col("skill_value", I32)],
      key=["character_id", "skill_id"])

table("character_reputation", max_rows=512, writer=MAP, diff=ROWS,
      doc="flags: the client's reputation bits (visible, at war, hidden, inactive...).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("faction_id", I32, content="faction"),
            col("standing", I32),
            col("flags", I32, default=0)],
      key=["character_id", "faction_id"])

table("character_action", max_rows=1024, writer=MAP, diff=ROWS,
      doc="action_type: spell, item, macro, equipment set (the game's numbering); button: the game's numbering.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("spec", I16, default=0, min=0),
            col("button", I16, min=0),
            col("action_id", I32),
            col("action_type", I16)],
      key=["character_id", "spec", "button"])

table("character_taxi_node", max_rows=1024, writer=MAP, diff=ROWS,
      doc="Known flight masters, one row each (~85 for a level 70): the nodes have a meaning (an administrator teaches "
          "all).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("node_id", I32, content="taxi_node")],
      key=["character_id", "node_id"])

table("character_taxi_path", max_rows=256, writer=MAP, diff=SET,
      doc="The flight in progress at logout, node by node.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("step", I16),
            col("node_id", I32, content="taxi_node")],
      key=["character_id", "step"])

table("character_currency", max_rows=256, writer=MAP, diff=ROWS, versions="w",
      doc="Currencies the client lists (the currency's number; the map turns it into its client's bit); amounts are "
          "items.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("currency_id", I32, content="currency_type")],
      key=["character_id", "currency_id"])

# ---------------------------------------------------------------------------------------------------------------------
# Achievements, criteria, equipment sets [map]
# ---------------------------------------------------------------------------------------------------------------------

table("character_achievement", max_rows=4096, writer=MAP, diff=ROWS, versions="w",
      doc="Achievements completed.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("achievement_id", I32, content="achievement"),
            col("completed_at", TIME)],
      key=["character_id", "achievement_id"])

table("character_criteria_progress", max_rows=32768, writer=MAP, diff=ROWS, versions="w",
      doc="Progress of the achievements' criteria.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("criteria_id", I32, content="achievement_criteria"),
            col("counter", I64),
            col("updated_at", TIME),
            col("failed", BOOL, default=0)],
      key=["character_id", "criteria_id"])

table("character_equipment_set", max_rows=16, writer=MAP, diff=SET, versions="w",
      doc="set_id: the id the client knows, durable, from the map's id reserve (kind equipment_set), never reused. "
          "Replaced as a set: set_id is UNIQUE outside the key, and two sets exchanging their index would be refused "
          "one row after the other.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("set_index", I16, min=0),
            col("set_id", I64, unique=True),
            col("name", TEXT(31)),
            col("icon_name", TEXT(100)),
            col("ignore_mask", I32, default=0)],
      key=["character_id", "set_index"])

table("character_equipment_set_item", max_rows=256, writer=MAP, diff=SET, parent="character_equipment_set", versions="w",
      doc="The items of a set.",
      cols=[col("character_id", CHARACTER_ID),
            col("set_index", I16),
            col("equip_slot", I16, min=0),
            col("item_id", I64)],
      key=["character_id", "set_index", "equip_slot"],
      refs=[fk(["character_id", "set_index"], "character_equipment_set", on_delete=CASCADE)])

# ---------------------------------------------------------------------------------------------------------------------
# Battleground, corpse, vanilla honor [map]
# ---------------------------------------------------------------------------------------------------------------------

table("character_battleground", writer=MAP, diff=ONE,
      doc="Where to come back after a battleground, while in one. instance_id: the live battleground (the login service's id).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("instance_id", I64),
            col("team", I16),
            col("join_map_id", I32, content="map"),
            col("join_x", F64),
            col("join_y", F64),
            col("join_z", F64),
            col("join_o", F64),
            col("mount_spell_id", I32, null=True, content="spell", versions="w")],
      key=["character_id"])

table("character_random_bg_win", writer=MAP, diff=ONE, versions="w",
      doc="The random battleground won today (reset lazily, as the periodic quests).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("won_at", TIME)],
      key=["character_id"])

table("character_corpse", writer=MAP, diff=ONE,
      doc="A dead character's corpse (one at most: bones are map state, not kept). corpse_id: durable, from the map's "
          "reserve (seen by the client).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("corpse_id", I64, unique=True),
            col("map_id", I32, content="map"),
            col("instance_id", I64, null=True, doc="the live instance (the login service's id)"),
            col("pos_x", F64),
            col("pos_y", F64),
            col("pos_z", F64),
            col("orientation", F64),
            col("corpse_type", I16),
            col("phase_mask", U32, default=1, versions="w", doc="uint32: 0xFFFFFFFF is every phase"),
            col("created_at", TIME)],
      key=["character_id"])

table("character_honor_kill", max_rows=65535, writer=MAP, diff=ROWS, versions="v",
      doc="The honorable kills of the current week, for the realm's weekly standing.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("kill_seq", I32),
            col("victim_kind", I16, doc="player, creature"),
            col("victim_id", I32),
            col("honor", F64),
            col("kill_type", I16, doc="honorable, dishonorable"),
            col("killed_at", TIME)],
      key=["character_id", "kill_seq"])
