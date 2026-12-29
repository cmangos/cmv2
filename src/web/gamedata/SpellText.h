// SPDX-License-Identifier: MIT
// The text of a spell as somebody can read it: "Hurls a fiery ball that causes $s1 Fire damage" with its numbers in place of $s1.
//
//     SpellNumbers numbers{...};                               // of this spell
//     spell_text(text, numbers, [&](std::uint32_t id) { ... }) // the text may ask for the numbers of another one
//
// What depends on who casts it (attack power, a talent they have) is not known here: a sum that needs it is left written out,
// "(5 + 0.02 * AP) * 4", and of two texts that depend on a talent, the one without it is taken.
//
// The text comes from the client's files, whatever they hold: nothing is taken for granted of it.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace cm::web
{

struct SpellNumbers
{
    struct Effect
    {
        double min = 0;
        double max = 0;
        std::int64_t period_ms = 0; // between two ticks; 0: none
        double radius = 0;
        std::int64_t targets = 0; // it jumps to so many
        std::int64_t misc = 0;
        double per_combo = 0;
        double amplitude = 0;
        double chain_amplitude = 0;
    };
    std::array<Effect, 3> effects{};
    std::int64_t duration_ms = 0; // below 0: until it is cancelled
    double range = 0;
    std::int64_t charges = 0;
    std::int64_t chance = 0;
    std::int64_t stack = 0;
    std::int64_t max_targets = 0;
    std::int64_t max_target_level = 0;
};

// The few words the numbers need, in the language of the text.
struct SpellWords
{
    std::string_view to = " to "; // "31 to 45"
    std::string_view seconds = " sec";
    std::string_view minutes = " min";
    std::string_view hours = " hrs";
    std::string_view days = " days";
    std::string_view until_cancelled = "until cancelled";
};
[[nodiscard]] SpellWords spell_words(std::string_view locale) noexcept; // "frFR"

using OtherSpell = std::function<std::optional<SpellNumbers>(std::uint32_t id)>;
[[nodiscard]] std::string spell_text(std::string_view text, SpellNumbers const& numbers, OtherSpell const& other, SpellWords const& words = {});

} // namespace cm::web
