// SPDX-License-Identifier: MIT
// What one who casts must still wait for: each spell's own recovery, its category's, the global one, and the schools an
// interruption closed. The client keeps the same list by itself, and shows the latest end of all that hold a spell back:
// so does this one, for both to agree.
//
// The time is given, in milliseconds of any clock that never goes back.
#pragma once

#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cm::spells
{

using Time = std::int64_t;

struct Cooldown
{
    std::uint32_t spell = 0;
    std::uint32_t item = 0; // the kind of item that cast it: its recovery is not the spell's; 0: none
    std::uint32_t category = 0;
    Time spell_end = 0; // 0: none
    Time category_end = 0;
    bool every_spell = false;
    bool held = false; // it has not begun: it waits for its event

    friend bool operator==(Cooldown const&, Cooldown const&) = default;
};

class Cooldowns
{
public:
    // The spell is cast. One that recovers from an event on is held until then.
    void start(std::uint32_t spell, std::uint32_t item, Recovery const& recovery, Time now);
    // What is kept of an earlier time: a character that comes back.
    void restore(Cooldown const& cooldown);
    // The event of a held spell (its aura ended). False: none was held, the client is not to be told.
    bool event(std::uint32_t spell, Recovery const& recovery, Time now);
    // It recovers at once, with what it made others wait for.
    void clear(std::uint32_t spell);
    void clear_all();
    // The global cooldown goes: a cast that did not happen gives it back.
    void clear_global(std::uint32_t category);
    // An interruption: no spell of these schools (a bit each) until `end`.
    void lock_schools(std::uint8_t schools, Time end);

    // What is left before the spell can be cast by this item (0: none), without the global cooldown. A held one never ends.
    static constexpr Time never = INT64_MAX;
    [[nodiscard]] Time left(gamedata::Spell const& spell, std::uint32_t item, std::uint32_t category, Time now) const noexcept;
    [[nodiscard]] Time global_left(gamedata::Spell const& spell, Time now) const noexcept;

    [[nodiscard]] std::span<const Cooldown> all() const noexcept { return m_cooldowns; }
    void forget_ended(Time now);

private:
    struct Global
    {
        std::uint32_t category = 0;
        Time end = 0;
    };
    struct Lock
    {
        std::uint8_t schools = 0;
        Time end = 0;
    };

    std::vector<Cooldown> m_cooldowns; // one for each spell and item
    std::vector<Global> m_globals;
    std::vector<Lock> m_locks;
};

} // namespace cm::spells
