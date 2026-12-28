// SPDX-License-Identifier: MIT
// client.db: the client's tables that the server and its administration page need, and their texts, for the three
// versions and every language in one SQLite file. Each run adds its client, or replaces what it had written.
//
//   dbc_spell          (expansion_mask, ID) ...           what has no language
//   dbc_spell_locale   (expansion_mask, locale, ID) ...   localized: a row for each language extracted
//   meta_build_info    key, value                         schema_version: the format of the part, parts::database
//   meta_expansion     expansion_mask, code, client_build
//   meta_locale_index  (locale, expansion_mask) ...       the clients extracted
//   meta_table_info    (table_name, expansion_mask, locale) ... the file each came from; locale '' for what has none
//
// expansion_mask: 1 for 1.12.1, 2 for 2.4.3, 4 for 3.3.5a; one of them a row.
//
// What has no language comes from the first client extracted of a version (meta_locale_index.gives_tables): the others
// only add their texts, so what the database holds does not hang on which one was run last.
#pragma once

#include "extract/Part.h"

namespace cm::extract
{

inline constexpr std::string_view database_file = "client.db";
inline constexpr std::uint32_t database_id = 0x434D4344; // "CMCD", its PRAGMA application_id

// Writes the client into <shared>/client.db, all of it or nothing. Answers no file: nothing of it is in `dir`. A table the
// client lacks, has in another shape or damaged is an error. A client.db of another format is made anew, which is noted.
[[nodiscard]] PartResult make_database(PartContext const& context);

} // namespace cm::extract
