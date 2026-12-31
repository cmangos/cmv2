// SPDX-License-Identifier: MIT
// What the world says of one who casts and of whom it casts on, for the checks (game/spells/Checks.h): the one place where their questions are answered.
//
// Known here: its life, how it stands and moves, the water, a roof over it (with the terrain), its points of combo, its form, stealth, what holds it (stunned, silenced...), what it
// carries and holds, its reputation, the area a spell asks for (one: 2.4.3); of the other, its side, whether it is of the same group, its life, its auras, where it stands and how it is turned.
//
// Nothing makes these yet, so that no spell is refused for them, or that what asks for them is always refused: a pet, a mount and a flight (their
// fields are read, nobody sets them), the forge or the fire to be near. Not told, so not checked: the hour, whether one may fly here, a battleground, a raid, the
// several areas of 3.3.5a.
//
// 1.12.1's client does not say which spells ask to be turned towards their target. A later one does, of the same spells: it is asked when it is there; else that
// is not checked, and the log says so.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/spells/Checks.h"
#include "gamedata/Spells.h"
#include "map/world/Items.h"
#include "map/world/MapCopy.h"

#include <memory>
#include <optional>
#include <vector>

namespace cm::map::world
{

class Situation
{
public:
    // `on`: entt::null, or whom it casts on, itself too. What its request alone knows is left to who asks: `request`.
    Situation(MapCopy& m, entt::entity who, gamedata::Spell const& spell, entt::entity on, client::SpellTargets const& targets);
    ~Situation();
    Situation(Situation const&) = delete;
    Situation& operator=(Situation const&) = delete;

    spells::Caster caster;
    spells::CasterState state;
    std::optional<spells::TargetState> target;
    spells::Request request; // where it is cast, how early it may be

private:
    void look_at_what_holds_it(MapCopy const& m, entt::entity who, gamedata::Spell const& spell);
    void look_at_the_place(MapCopy& m, entt::entity who, gamedata::Spell const& spell, client::SpellTargets const& targets);

    std::unique_ptr<spells::Auras> m_own;
    std::unique_ptr<spells::Auras> m_its;
    std::unique_ptr<spells::Belongings> m_things;
    std::vector<spells::Hold> m_holds;
};

[[nodiscard]] spells::Powers powers_of(MapCopy const& m, entt::entity who);

// Under the open sky; nothing: nobody knows.
[[nodiscard]] std::optional<bool> is_outdoors(MapCopy const& m, entt::entity who);

// What a spell of the ranged weapon shoots, as those who look on are shown it; nothing: it takes none, or nobody knows.
[[nodiscard]] std::optional<client::Ammunition> what_it_shoots(MapCopy const& m, entt::entity who, gamedata::Spell const& spell);

// What the spell uses up, of what it carries, what it shoots too: added to the losses. False: it lacks some.
[[nodiscard]] bool use_up(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Deal& deal);

} // namespace cm::map::world
