// SPDX-License-Identifier: MIT
// What an event sets off among the auras of one unit: a blow, a spell, a tick, a death. Numbers in, a short list out; no world, no packet, no clock:
// the time, the dice and who is there are given. What each aura listens for: ProcTable.h.
//
//    first     the events nobody here listens to: one AND, and it is over. Nearly all of them
//    then      each aura that listens, from the highest place to the lowest: the last one put goes off first
//    then      the event itself, what the aura asks of it, its rest; and only then the dice, once for an aura
//    a win     each of its effects that is concerned acts, a charge is spent, the rest begins
//    a miss    costs nothing, but for the spells the client marks: a charge, or the rest all the same
//    at rest   the event is lost, not put off
//
// What goes off is `instant` (told before the event itself is) or not: then at the next batch of the server, 400 ms after a spell. Whoever has the
// world keeps the second ones for later, and looks at the target again at that moment.
//
// A spell set off by an aura is an event like another, marked `by_a_proc`: it sets nothing off in its turn, unless the client says so of one or of the
// other. Nothing else is needed for no aura to go round for ever.
#pragma once

#include "game/spells/Checks.h"
#include "game/spells/Modifiers.h"
#include "game/spells/ProcTable.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace cm::spells
{

struct ProcEvent
{
    enum class Kind : std::uint8_t
    {
        blow,  // of a weapon by itself (no spell), or a spell that lands, one at a time: each target, each shot of a channel
        tick,  // of an aura
        cast,  // a spell leaves; it has not landed yet
        kill,  // once the damage is told
        death,
        heartbeat, // each 5 s
    };
    enum class Hand : std::uint8_t
    {
        main,
        off,
        ranged,
    };
    Kind kind = Kind::blow;
    Hand hand = Hand::main; // of the weapon, for a blow without a spell and for its speed
    bool helpful = false;   // the spell is, for whom it lands on
    bool by_a_proc = false;
    bool rewarding = false; // of a kill: it gives experience or honour. Never in a duel
    std::uint8_t schools = 1;
    std::uint8_t shares = 1; // of a shot or a tick of a channel: how many of them the whole channel makes
    std::uint16_t on = proc_on::hit; // hit or crit, or why it did not land; what is blocked and absorbed is added from the numbers
    gamedata::Spell const* spell = nullptr;
    std::uint32_t cast = 0; // a number for each cast, the same for all it does, all the shots of a channel; 0: not told
    std::uint32_t damage = 0; // what got through
    std::uint32_t absorbed = 0;
    std::uint32_t blocked = 0;
    std::uint32_t healed = 0;
    std::uint32_t gained = 0; // what of it was not too much
    std::uint32_t cost = 0;   // what the spell cost whoever cast it
};
enum class ProcSide : std::uint8_t
{
    done,
    taken,
};
// The bits of proc_type_mask an event is, for who did it or for whom it was done to.
[[nodiscard]] std::uint32_t events_of(ProcEvent const& event, ProcSide side, link::Expansion version) noexcept;

// Who has the auras, at that moment.
struct ProcBearer
{
    std::uint64_t id = 0; // any number, as long as it is the same one
    bool player = true;   // what must be worn and what a kill gives are asked of players only
    bool sitting = false;
    std::optional<bool> outdoors{}; // nothing: not known, not asked
    std::array<std::uint32_t, 3> weapon_ms{2000, 2000, 2000}; // by ProcEvent::Hand: as written on the weapon, whatever the haste
    std::array<std::uint32_t, 3> weapon_damage{};             // on the average
    std::span<const Equipped> worn{};                         // what can be used of it, as Belongings::worn()
    std::uint32_t health = 0; // all of it, not what is left
    std::uint32_t mana = 0;   // likewise; 0: it uses none
    std::uint32_t attack_power = 0;
    Modifiers const* modifiers = nullptr; // of its talents, on the chance
};
// The other one of the event. Itself, for what one does to oneself.
struct ProcOther
{
    std::uint64_t id = 0;
    std::uint32_t health = 0; // all of it
    std::uint32_t mana = 0;   // what its class has at its level; 0: it uses none
};

struct Proc
{
    ProcLine const* line = nullptr; // what of the aura goes off; null: only a charge that a miss burned
    std::uint16_t place = 0;        // of the aura
    ProcAct act = ProcAct::nothing;
    ProcTo to = ProcTo::self;       // never `side`: settled. A spell that goes to its own caster (Targets.h) is cast by who gets it, whoever that is
    bool instant = false;
    bool named = false; // ProcLine::named
    bool spends = false;            // a charge of the aura: once for an event, on its first line. Without any left, the aura is to be taken away
    std::uint32_t cast = 0;
    std::optional<std::int32_t> amount{}; // instead of that of the spell
};

// The auras of one unit that listen.
class Procs
{
public:
    struct Aura
    {
        std::uint16_t place = 0;            // as the client is told; the higher goes off first
        std::span<const ProcLine> lines{};  // ProcTable::of()
        std::uint8_t effects = 7;           // those it has on this unit, a bit each
        std::uint16_t charges = 0;          // 0: it has none to count
        std::uint64_t caster = 0;           // as ProcBearer::id
        std::array<std::int32_t, 3> amounts{};
    };
    // An aura comes, or comes again at the same place: its rest goes on then, even while it has no effect. One without lines is nothing here.
    void put(Aura const& aura);
    void take(std::uint16_t place);
    void clear() noexcept;

    [[nodiscard]] std::uint32_t events() const noexcept { return m_events; } // all that is listened to
    [[nodiscard]] std::size_t size() const noexcept { return m_auras.size(); }
    [[nodiscard]] std::uint16_t charges(std::uint16_t place) const noexcept;

    using Dice = std::function<double()>; // 0 to 1, 1 never
    // What goes off, added to `out` in its order. The charges and the rests are counted here, at once: the same charge is never spent twice, even when
    // what it does waits. `now`: ms of a clock that never goes back.
    void happen(link::Expansion version, ProcSide side, ProcEvent const& event, ProcBearer const& self, ProcOther const& other, std::uint64_t now,
                Dice const& dice, std::vector<Proc>& out);

private:
    struct Entry
    {
        Aura aura;
        std::uint32_t events = 0; // 0: its last charge is spent
        std::uint32_t last_cast = 0;  // that set it off
        std::uint32_t last_throw = 0; // for which the dice were thrown
        std::uint64_t rests_until = 0;
    };
    void count_events() noexcept;

    std::vector<Entry> m_auras; // from the highest place
    std::uint32_t m_events = 0;
};

// Whether an event is one for this line, without its rest or its chance.
[[nodiscard]] bool is_for(ProcLine const& line, std::uint32_t events, ProcEvent const& event) noexcept;
// 0 to 1.
[[nodiscard]] double chance_of(ProcLine const& line, ProcSide side, ProcEvent const& event, ProcBearer const& self) noexcept;
[[nodiscard]] constexpr double per_minute(double ppm, std::uint32_t weapon_ms) noexcept
{
    return ppm * weapon_ms / 60'000.0;
}
// The enchantment of a weapon, a poison: not an aura. Whether this event of that weapon may set it off; its chance is in the client, or
// per_minute(ProcNotes::enchantment_ppm()). What is absorbed whole does it too. Always instant.
[[nodiscard]] bool may_set_off_enchantments(ProcEvent const& event) noexcept;

} // namespace cm::spells
