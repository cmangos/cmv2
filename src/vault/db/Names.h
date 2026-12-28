// SPDX-License-Identifier: MIT
// The names of the characters: how one is written, and which ones are the same.
//
//   1. the name is UTF-8; it is normalised: its first letter in upper case, every other letter in lower case. Case is
//      only known for Latin (basic, Latin-1, Latin Extended-A up to U+012F, capital sharp s) and Cyrillic letters: the
//      case of cm/link/Text.h (lower_letter, upper_letter, fold_case), the one every service compares names with;
//   2. its length, counted in characters, is between the realm's minimum (2 by default) and 12;
//   3. every character is a letter of one alphabet, the same for the whole name: by default extended Latin, Cyrillic
//      or East Asian (Hangul, kana, CJK ideographs, half-width forms). No digit, no space, no sign, no mix.
// The realm's naming rules (RealmSettings::naming) choose the minimum length and the alphabets allowed.
//
// Names are compared through their key: every letter in lower case (link::fold_case). "Maria", "MARIA" and "maria"
// share one key.
#pragma once

#include <cm/link/msg/Realm.h>
#include <cm/link/msg/StoreScreen.h>

#include <string>
#include <string_view>

namespace cm::vault
{

struct NameCheck
{
    cm::link::msg::NameProblem problem = cm::link::msg::NameProblem::none; // none: the name is valid
    std::string name; // normalised (when valid)
    std::string key;  // its key (when valid)
};

// Normalises `input` and checks it against `rules`.
[[nodiscard]] NameCheck check_name(std::string_view input, cm::link::msg::NamingRules const& rules);

// The key of a name (every letter in lower case). Text that is not UTF-8 keeps its bytes.
[[nodiscard]] std::string name_key(std::string_view name);

} // namespace cm::vault
