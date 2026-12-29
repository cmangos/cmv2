# SPDX-License-Identifier: MIT
"""What the domains of a character belong to. The store alone writes these tables: they do not travel, and only the columns
that a key of a domain reaches are described."""
from dsl import *

table("character_identity", writer=STORE,
      doc="Who a character is: its realm, its account, its name, its looks (src/vault/db/Database.h).",
      cols=[col("character_id", CHARACTER_ID)],
      key=["character_id"])

table("item_holder", writer=STORE,
      doc="What holds items: a character, a mail, an auction, a guild bank.",
      cols=[col("holder_kind", I16),
            col("holder_id", I64),
            col("realm_id", REALM)],
      key=["holder_kind", "holder_id"],
      uniques=[["holder_kind", "holder_id", "realm_id"]])
