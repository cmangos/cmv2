// SPDX-License-Identifier: MIT
// To hear of what happens on a map, instead of asking at every turn: an aura came or went, a blow was struck, somebody entered combat, died, lives again.
//
//   told after   the action is over, all of it: at the end of what is due, of a packet, of a step of the turn. Nothing is half done then, so who hears may do
//                whatever the world does. What happened first is told first
//   by map       each has its own. What is on two maps is heard on each
//   who listens  a subject, on every map, for good: to.hears<Died>(&mourn) (Subjects.h);
//                or anything else, on one map, for as long as it keeps the receipt:
//                    Receipt its = listen<Died>(m, [](MapCopy& m, Died const& it) { ... });
//                It hears of what happens from then on. To let the receipt go is to hear no more, at any time, from inside the call too
//   may it       listen to more, stop others, do things that happen in their turn: those are told next, not inside. So nothing is ever called within itself;
//                what sets itself off without an end is cut, and the log says it
//   an EntityRef never an entity: it may be gone when it is told (m.find() is entt::null then), it died perhaps since
//   costs        next to nothing when nobody listens. What is long to gather is gathered after is_heard<Struck>(m)
//
// To add one: its struct, its name in Happening, and happened(m, It{...}) where it is done.
// What is there already when a player comes in (its auras) is no happening. This is for the server itself; what mods will be given is another matter.
#pragma once

#include "map/world/Blows.h"
#include "map/world/MapCopy.h"

#include <cm/bytes/Function.h>

#include <cstdint>
#include <memory>
#include <tuple>
#include <variant>
#include <vector>

namespace cm::map::world
{

enum class Ending : std::uint8_t // why an aura is no more
{
    removed, // by its player, by a step, by the end of its cast or of a duel...
    over,    // its time was
    broken,  // by a blow
    dispelled, // or stolen
    replaced,
    death,
};

struct AuraPut // that was cast: never a passive
{
    EntityRef on{};
    std::uint64_t caster = 0;
    std::uint32_t aura = 0; // Aura::id
    std::uint32_t spell = 0;
    std::uint8_t stacks = 1;
    bool harmful = false;
    bool again = false; // it was there, and begins again
};
struct AuraGone // likewise
{
    EntityRef on{};
    std::uint64_t caster = 0;
    std::uint32_t aura = 0;
    std::uint32_t spell = 0;
    bool harmful = false;
    Ending why = Ending::removed;
};
struct Struck // or missed: given by one, taken by the other
{
    EntityRef by{}; // nobody: the world
    EntityRef on{};
    Hit hit{};
    Taken taken{};
};
struct SpellGone // it left: SMSG_SPELL_GO is told, nothing of it landed on another yet
{
    EntityRef by{};
    EntityRef on{}; // whom it is cast on, itself too
    std::uint32_t spell = 0;
    bool harmful = false;
    bool by_a_proc = false;
    FromCast from{};
};
struct SpellLanded // on this one, all of it, and struck nobody: Struck says the others, and those that missed. A tick that heals too
{
    EntityRef by{}; // nobody: it is gone
    EntityRef on{};
    std::uint32_t spell = 0;
    std::uint32_t healed = 0;
    std::uint32_t gained = 0; // what of it was not too much
    bool harmful = false;
    bool critical = false;
    bool tick = false;
    bool by_a_proc = false;
    FromCast from{};
};
struct CombatBegan
{
    EntityRef who{};
    EntityRef with{};
};
struct CombatEnded
{
    EntityRef who{};
};
struct Died
{
    EntityRef who{};
    EntityRef by{}; // nobody
    std::uint32_t spell = 0;
};
struct LivesAgain
{
    EntityRef who{};
};
using Happening = std::variant<AuraPut, AuraGone, Struck, SpellGone, SpellLanded, CombatBegan, CombatEnded, Died, LivesAgain>;

// F of each of them.
template <template <class> class F, class Of>
struct ForEachOf;
template <template <class> class F, class... E>
struct ForEachOf<F, std::variant<E...>>
{
    using type = std::tuple<F<E>...>;
};
template <template <class> class F>
using ForEach = typename ForEachOf<F, Happening>::type;

template <class E>
using Hears = void (*)(MapCopy&, E const&); // of a subject
template <class E>
using AllHear = std::vector<Hears<E>>;
template <class E>
[[nodiscard]] std::vector<Hears<E>> const& subjects_that_hear(MapCopy const& m); // Subjects.h

struct Ear
{
    std::uint64_t since = 0; // it hears of those with a number above it
    bool off = false;
};
template <class E>
struct EarFor : Ear
{
    cm::move_only_function<void(MapCopy&, E const&)> run;
};

// May outlive its map.
class [[nodiscard]] Receipt
{
public:
    Receipt() = default;
    explicit Receipt(std::weak_ptr<Ear> ear) : m_ear(std::move(ear)) {}
    Receipt(Receipt&& other) noexcept : m_ear(std::exchange(other.m_ear, {})) {}
    Receipt& operator=(Receipt&& other) noexcept
    {
        if (this != &other)
        {
            drop();
            m_ear = std::exchange(other.m_ear, {});
        }
        return *this;
    }
    Receipt(Receipt const&) = delete;
    Receipt& operator=(Receipt const&) = delete;
    ~Receipt() { drop(); }

    void drop() noexcept
    {
        if (auto const ear = m_ear.lock())
            ear->off = true;
        m_ear.reset();
    }
    [[nodiscard]] bool listens() const noexcept { return !m_ear.expired(); }

private:
    std::weak_ptr<Ear> m_ear;
};

// Of one map, in its registry's context.
class Happenings
{
public:
    static constexpr std::uint8_t deepest = 8;       // what is done by who heard of what was done by who heard...
    static constexpr std::size_t most_in_turn = 10'000; // of those, before the map goes on

    template <class E, class F>
    Receipt listen(F f)
    {
        auto ear = std::make_shared<EarFor<E>>();
        ear->since = m_last;
        ear->run = std::move(f);
        ears<E>().push_back(ear);
        return Receipt{ear};
    }
    template <class E>
    [[nodiscard]] bool is_heard() const noexcept
    {
        return !std::get<Ears<E>>(m_ears).empty();
    }
    void add(MapCopy& m, Happening happening);
    // Those that wait, and those they bring about. Called by the world alone, between two actions.
    void tell(MapCopy& m);

private:
    template <class E>
    using Ears = std::vector<std::shared_ptr<EarFor<E>>>;
    template <class E>
    Ears<E>& ears() noexcept
    {
        return std::get<Ears<E>>(m_ears);
    }
    template <class E>
    void tell_one(MapCopy& m, E const& it, std::uint64_t number);
    template <class E>
    void forget_the_deaf()
    {
        std::erase_if(ears<E>(), [](auto const& ear) { return ear->off; });
    }

    struct Waiting
    {
        Happening it;
        std::uint64_t number = 0;
        std::uint8_t depth = 0;
    };
    ForEach<Ears> m_ears;
    std::vector<Waiting> m_waiting;
    std::uint64_t m_last = 0;
    std::uint8_t m_depth = 0;       // of the one that is told now
    std::size_t m_brought_about = 0; // since tell() began
    bool m_telling = false;
    bool m_said = false; // in the log
};

template <class E>
[[nodiscard]] bool is_heard(MapCopy const& m)
{
    if (!subjects_that_hear<E>(m).empty())
        return true;
    auto const* const all = m.registry().ctx().template find<Happenings>();
    return all != nullptr && all->template is_heard<E>();
}

void to_be_told(MapCopy& m, Happening happening);

template <class E>
void happened(MapCopy& m, E const& it)
{
    if (is_heard<E>(m))
        to_be_told(m, Happening{it});
}

template <class E, class F>
Receipt listen(MapCopy& m, F f)
{
    return m.registry().ctx().template emplace<Happenings>().template listen<E>(std::move(f));
}

// All that waits, on all the maps: for the world, between two actions.
void tell_happenings(Shared& shared);

} // namespace cm::map::world
