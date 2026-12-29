# SPDX-License-Identifier: MIT
"""What travels: the two rows every character has, in an image and in a full state. The map writes them whole when they changed."""
from dsl import *

OWNER = dict(ref=ref("character_identity", "character_id"), on_delete=CASCADE)   # gone with the character

table("character_place", writer=MAP, diff=ONE, required=True,
      doc="Where the character is, and where it comes back if its map falls (the entrance of the instance it is in).",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("map_id", I32, min=0, content="map"),
            col("zone_id", I32, min=0, content="area"),
            col("pos_x", F64),
            col("pos_y", F64),
            col("pos_z", F64),
            col("orientation", F64),
            col("instance_id", I64, null=True, doc="the live instance; absent: a map with one copy only"),
            col("return_map_id", I32, null=True, min=0, content="map", doc="absent: it comes back where it is"),
            col("return_x", F64, null=True),
            col("return_y", F64, null=True),
            col("return_z", F64, null=True),
            col("return_o", F64, null=True)],
      key=["character_id"],
      rules=[same_null("return_map_id", "return_x"),
             same_null("return_map_id", "return_y"),
             same_null("return_map_id", "return_z"),
             same_null("return_map_id", "return_o")])

table("character_progress", writer=MAP, diff=ONE, required=True,
      doc="Its level, its money, its health, its time played.",
      cols=[col("character_id", CHARACTER_ID, **OWNER),
            col("level", I16, min=1, max=255),
            col("xp", I64, min=0),
            col("money", I64, min=0),
            col("health", I64, min=0),
            col("played_total", DURATION_S, min=0, default=0, doc="seconds"),
            col("played_level", DURATION_S, min=0, default=0, doc="seconds, at this level"),
            col("logout_at", TIME, null=True, writer=STORE)],
      key=["character_id"])
