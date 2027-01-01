// SPDX-License-Identifier: MIT
// The rules of the game that a server may want otherwise, a number each: their names, what they are worth in the original game, between what
// they may go. Who plays by them (the maps) reads one value, the final one: whether somebody changed it, it does not know.
//
// To add one: a line here, and `rules.of(Rule::...)` where it is used. A number that the clients impose is no rule: it stays in the code.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cm::rules
{

enum class Rule : std::uint8_t
{
    duel_countdown,
    duel_leave_distance,
    duel_return_distance,
    duel_return_time,
    duel_answer_time,
    duel_flag_display,
    combat_leave_time,
    combat_control_time,
    combat_control_forget,
    combat_break_damage,
    combat_break_spread,
    combat_critical_heal,
    combat_fist_speed,
    combat_overpower_time,
    combat_flee_least,
    combat_flee_most,
    combat_wander_distance,
    cast_early,
    cast_area_targets,
    cast_cone_angle,
    cast_jump_distance,
    cast_moving_distance,
    cast_steal_time,
    proc_delay,
    death_release_time,
    death_delay_step,
    death_delay_count,
    death_delay_forget,
    death_bones_time,
    death_living_distance,
    death_corpse_part,
    death_corpse_reach,
    fall_damage,
    fall_safe_height,
    regen_health,
    regen_mana,
    regen_energy,
    regen_mana_delay,
    power_rage_loss,
    power_runic_loss,
    power_rune_time,
    sight_distance,
    sight_margin,
    sight_transport,
    chat_say_distance,
    chat_yell_distance,
    chat_emote_distance,
    chat_who_time,
    logout_time,
    xp_rate,
    xp_rate_kill,
    xp_rate_quest,
    xp_rate_explore,
    xp_explore_above,
    xp_explore_below,
    xp_explore_loss,
    xp_explore_least,
    weather_enabled,
    weather_interval,
    weather_rate,
    weather_gets_better,
    weather_gets_worse,
    flight_speed,
    mail_price,
    mail_delay,
    mail_days,
    mail_days_with_price,
    mail_days_read,
    mail_box_size,
    mail_shown,
    mail_both_sides,
    mail_distance,
    mail_box_display,
    mail_copy_item,
    mail_days_from_master,
};

// Where the page of the administrators has it.
enum class Level : std::uint8_t
{
    common,   // in sight: what one sets to have the server one wants
    more,     // folded under the first ones
    advanced, // on a page of its own: how the game goes, that few but the mods ever change
};
[[nodiscard]] constexpr std::string_view name_of(Level level) noexcept
{
    return level == Level::common ? "common" : level == Level::more ? "more" : "advanced";
}

struct RuleDef
{
    Rule rule{};
    std::string_view name;
    double original = 0;
    double min = 0;
    double max = 0;
    std::string_view unit;
    std::string_view description;
    Level level = Level::common;
};

inline constexpr std::array<RuleDef, 75> all{{
    {Rule::duel_countdown, "duel.countdown", 3, 1, 60, "seconds", "Between the moment a duel is accepted and its beginning"}, // below 1, the clients count for ever
    {Rule::duel_leave_distance, "duel.leave_distance", 50, 5, 500, "yards", "Who goes farther than this from the flag of its duel is told to come back"},
    {Rule::duel_return_distance, "duel.return_distance", 40, 5, 500, "yards", "How near the flag it must come back", Level::more},
    {Rule::duel_return_time, "duel.return_time", 10, 1, 600, "seconds", "How long it has for that, before it has lost (its client always shows 10)", Level::more},
    {Rule::duel_answer_time, "duel.answer_time", 65, 5, 600, "seconds", "A duel nobody answers is called off after this (the clients refuse by themselves after 60)", Level::more},
    {Rule::duel_flag_display, "duel.flag_display", 787, 1, 65535, "model", "What the flag of a duel looks like: a number of the clients' GameObjectDisplayInfo. One they do not have: they show nothing", Level::advanced},
    {Rule::combat_leave_time, "combat.leave_time", 5, 0, 600, "seconds", "How long one stays in combat after the last blow or hostile spell; it ends within the two seconds that follow"},
    {Rule::combat_control_time, "combat.control_time", 10, 1, 600, "seconds", "What stuns, frightens or roots a player holds it no longer than this when another player cast it (since 2.4.3)", Level::more},
    {Rule::combat_control_forget, "combat.control_forget", 15, 0, 600, "seconds", "The same again holds half as long, then a quarter, then not at all; it is whole again this long after the end of the last", Level::more},
    {Rule::combat_break_damage, "combat.break_damage", 1, 0, 100, "times", "The damage that a root or a fear bears before it breaks, as many times that of the original game; 0: the first blow breaks it", Level::more},
    {Rule::combat_break_spread, "combat.break_spread", 0.5, 0, 1, "times", "How much of it chance adds or takes away, each time: 0.5, from half to half as much again; 0: always the same", Level::advanced},
    {Rule::combat_critical_heal, "combat.critical_heal", 1.5, 1, 10, "times", "What a critical heal gives, as many times the others", Level::more},
    {Rule::combat_fist_speed, "combat.fist_speed", 2, 0.5, 10, "seconds", "How long a swing lasts of who has nothing in its hand", Level::advanced},
    {Rule::combat_overpower_time, "combat.overpower_time", 5, 1, 60, "seconds", "How long a warrior may overpower who dodged its blow", Level::advanced},
    {Rule::combat_flee_least, "combat.flee_least", 20, 5, 100, "yards", "How far runs who is frightened before it turns elsewhere, at the least", Level::advanced},
    {Rule::combat_flee_most, "combat.flee_most", 40, 5, 100, "yards", "The same, at the most", Level::advanced},
    {Rule::combat_wander_distance, "combat.wander_distance", 4.5, 1, 50, "yards", "How far who is confused strays from where it was", Level::advanced},
    {Rule::cast_early, "cast.early", 0.4, 0, 1.5, "seconds", "How long before the end of a recovery a spell is let go already: what a client asks does not come that regularly", Level::advanced},
    {Rule::cast_area_targets, "cast.area_targets", 10, 0, 1000, "targets", "The damage a spell does at once to all those around is whole for this many; for more of them, each has less, and they have as much together (3.3.5a). 0: never less", Level::more},
    {Rule::cast_cone_angle, "cast.cone_angle", 104, 1, 360, "degrees", "How wide a spell goes that strikes all those in front, half on each side", Level::advanced},
    {Rule::cast_jump_distance, "cast.jump_distance", 10, 0, 100, "yards", "How far a spell jumps from one to the next: lightning, a cleave, a healing (a quarter farther in 3.3.5a)", Level::advanced},
    {Rule::cast_moving_distance, "cast.moving_distance", 2, 0, 50, "yards", "How much farther goes a spell that strikes around who casts it, or in front, while it runs", Level::advanced},
    {Rule::cast_steal_time, "cast.steal_time", 120, 1, 3600, "seconds", "How long the thief has an effect that was stolen, at the most (Spellsteal)", Level::advanced},
    {Rule::proc_delay, "proc.delay", 0.4, 0, 5, "seconds", "What an aura or a talent sets off comes this long after the spell that did it; after a blow of a weapon, up to twice that. Those that go with the blow itself never wait", Level::advanced},
    {Rule::death_release_time, "death.release_time", 360, 1, 3600, "seconds", "Who is dead and does not release its spirit is released after this (its client always shows 6 minutes)"},
    {Rule::death_delay_step, "death.delay_step", 30, 0, 600, "seconds", "How much longer a ghost waits for its corpse with each death that follows another soon; the first one: nothing"},
    {Rule::death_delay_count, "death.delay_count", 4, 0, 20, "deaths", "How many of them count, at most: 4 of 30 seconds, two minutes. 0: nobody ever waits"},
    {Rule::death_delay_forget, "death.delay_forget", 150, 1, 86400, "seconds", "One of them is forgotten each time this goes by", Level::more},
    {Rule::death_bones_time, "death.bones_time", 3600, 1, 86400, "seconds", "How long the bones of a corpse stay, once its player lives again", Level::more},
    {Rule::death_living_distance, "death.living_distance", 40, 0, 533, "yards", "How near its corpse a ghost sees the living again", Level::more},
    {Rule::death_corpse_part, "death.corpse_part", 0.5, 0, 1, "times", "Who takes its corpse back has this much of its health, of its mana and of its energy; 0: one point of health"},
    {Rule::death_corpse_reach, "death.corpse_reach", 40, 1, 40, "yards", "How near its corpse a ghost may take it back (the clients show their button at 40, whatever this says)", Level::advanced},
    {Rule::fall_damage, "fall.damage", 1, 0, 100, "times", "What a fall costs, as many times that of the original game, all the health at most; 0: nothing"},
    {Rule::fall_safe_height, "fall.safe_height", 14.57, 3, 1000, "yards", "A fall of less than this costs nothing, and a higher one what it goes beyond it", Level::more}, // below 3, a jump would hurt
    {Rule::regen_health, "regen.health", 1, 0, 100, "times", "The health that comes back by itself, as many times that of the original game"},
    {Rule::regen_mana, "regen.mana", 1, 0, 100, "times", "The mana that comes back by itself, likewise"},
    {Rule::regen_energy, "regen.energy", 1, 0, 100, "times", "The energy, likewise"},
    {Rule::regen_mana_delay, "regen.mana_delay", 5, 0, 60, "seconds", "How long the mana comes back more slowly after a spell; not in 3.3.5a, whose clients count 5 by themselves", Level::advanced},
    {Rule::power_rage_loss, "power.rage_loss", 1, 0, 100, "times", "The rage that goes away out of combat, as many times that of the original game; 0: it stays", Level::more},
    {Rule::power_runic_loss, "power.runic_loss", 1, 0, 100, "times", "The runic power, likewise (3.3.5a)", Level::more},
    {Rule::power_rune_time, "power.rune_time", 10, 1, 120, "seconds", "How long a rune of a death knight takes to come back (3.3.5a)", Level::more},
    {Rule::sight_distance, "sight.distance", 100, 20, 533, "yards", "Players and what stands in the world come into view this far; the farther, the more a crowd costs"},
    {Rule::sight_margin, "sight.margin", 25, 0, 200, "yards", "How much farther they must go to be out of view again: else they would blink at the edge", Level::advanced},
    {Rule::sight_transport, "sight.transport", 300, 100, 5000, "yards", "Ships and zeppelins come into view this far, whatever sight.distance says (the official servers of 3.3.5a: 1250)", Level::more},
    {Rule::chat_say_distance, "chat.say_distance", 25, 1, 533, "yards", "How far one hears who speaks"},
    {Rule::chat_yell_distance, "chat.yell_distance", 300, 1, 1000, "yards", "How far one hears who yells"},
    {Rule::chat_emote_distance, "chat.emote_distance", 25, 1, 533, "yards", "How far the line of an emote is read, /wave or /me"},
    {Rule::chat_who_time, "chat.who_time", 5, 0, 600, "seconds", "Between two /who of a player: one that comes sooner gets no answer; 0: none is refused", Level::more},
    {Rule::logout_time, "logout.time", 20, 0, 600, "seconds", "How long one sits before it leaves the game; 0: at once, as a game master (the clients always show 20)"},
    {Rule::xp_rate, "xp.rate", 1, 0, 1000, "times", "All the experience one earns, as many times that of the original game; those of a kind, below, come on top of it"},
    {Rule::xp_rate_kill, "xp.rate_kill", 1, 0, 1000, "times", "That of the monsters, on top of xp.rate"},
    {Rule::xp_rate_quest, "xp.rate_quest", 1, 0, 1000, "times", "That of the quests, on top of xp.rate"},
    {Rule::xp_rate_explore, "xp.rate_explore", 1, 0, 1000, "times", "That of the places one discovers, on top of xp.rate"},
    {Rule::xp_explore_above, "xp.explore_above", 5, 0, 255, "levels", "How far above the level of a place one still earns all it is worth when one discovers it", Level::advanced},
    {Rule::xp_explore_below, "xp.explore_below", 5, 0, 255, "levels", "How far above one's own level a place counts: a higher one gives no more than one of that level", Level::advanced},
    {Rule::xp_explore_loss, "xp.explore_loss", 5, 0, 100, "percent", "What is lost of it for each level one is above, beyond xp.explore_above", Level::advanced},
    {Rule::xp_explore_least, "xp.explore_least", 10, 0, 100, "percent", "What is left of it at the least, however far above one is", Level::advanced},
    {Rule::weather_enabled, "weather.enabled", 1, 0, 1, "on/off", "Whether it rains, snows and blows; 0: fine everywhere, but where a game master says otherwise"},
    {Rule::weather_interval, "weather.interval", 1800, 10, 86400, "seconds", "How often the weather of a place may change, by one degree at a time", Level::more},
    {Rule::weather_rate, "weather.rate", 1, 0, 100, "times", "How much of the time it rains, snows or blows, as many times what the table weather says, all of it at most; a place where it always does is left alone"},
    {Rule::weather_gets_better, "weather.gets_better", 35, 1, 100, "percent", "Bad weather is one degree lighter, or over, so often each time it may change: the less, the longer it lasts, and the more rarely it comes, for it is there as much of the time", Level::more},
    {Rule::weather_gets_worse, "weather.gets_worse", 15, 0, 100, "percent", "One degree heavier, so often; with weather.gets_better, no more than each time. 0: always light", Level::more},
    {Rule::flight_speed, "flight.speed", 30, 1, 50, "yards a second", "How fast the taxis fly, but for those of the table flight_mount that have a speed of their own"}, // the clients go no faster than 50
    {Rule::mail_price, "mail.price", 30, 0, 1000000, "copper", "What a letter costs; with items, that much for each of them (their clients always show 30)"},
    {Rule::mail_delay, "mail.delay", 3600, 0, 2592000, "seconds", "How long a letter with items is on its way; at once between the characters of one account, but in 1.12.1, where money takes as long too"},
    {Rule::mail_days, "mail.days", 30, 1, 365, "days", "How long a letter stays in a mailbox (a day more in 3.3.5a). It goes back then with what is in it, once; else it is gone"},
    {Rule::mail_days_with_price, "mail.days_with_price", 3, 1, 365, "days", "The same, for one whose items are to be paid for", Level::more},
    {Rule::mail_days_read, "mail.days_read", 3, 0, 365, "days", "A letter that was read stays no longer than this in 1.12.1, unless it has a price (its clients show 3); 0: as long as the others", Level::more},
    {Rule::mail_box_size, "mail.box_size", 100, 1, 10000, "letters", "Nobody can write to a character that has this many", Level::more},
    {Rule::mail_shown, "mail.shown", 50, 1, 255, "letters", "How many its client is shown at once, the last ones first; the others come as these are taken out", Level::advanced},
    {Rule::mail_both_sides, "mail.both_sides", 0, 0, 1, "on/off", "Whether the Alliance and the Horde write to each other; a game master always may"},
    {Rule::mail_distance, "mail.distance", 10, 1, 100, "yards", "How near a mailbox one must be (5 in the original game: who was a step too far saw his mailbox dead for a minute)", Level::more},
    {Rule::mail_box_display, "mail.box_display", 1907, 1, 65535, "model", "What the mailbox that a game master puts down looks like: a number of the clients' GameObjectDisplayInfo", Level::advanced},
    {Rule::mail_copy_item, "mail.copy_item", 8383, 1, 16777215, "item", "What one has when he keeps the text of a letter: the number of an item that is read", Level::advanced},
    {Rule::mail_days_from_master, "mail.days_from_master", 90, 1, 365, "days", "How long a letter stays that a game master wrote while he shows himself as one (.gm on); one to be paid for: mail.days_with_price", Level::more},
}};

[[nodiscard]] constexpr bool in_order() noexcept
{
    for (std::size_t i = 0; i < all.size(); ++i)
        if (static_cast<std::size_t>(all[i].rule) != i || all[i].original < all[i].min || all[i].original > all[i].max)
            return false;
    return true;
}
static_assert(in_order(), "the rules go in the order of their enumeration, each within its bounds");

[[nodiscard]] constexpr RuleDef const* find_rule(std::string_view name) noexcept
{
    for (auto const& one : all)
        if (one.name == name)
            return &one;
    return nullptr;
}

class Rules // the final values
{
public:
    constexpr Rules() noexcept // the original game
    {
        for (std::size_t i = 0; i < all.size(); ++i)
            m_values[i] = all[i].original;
    }
    [[nodiscard]] constexpr double of(Rule rule) const noexcept { return m_values[static_cast<std::size_t>(rule)]; }
    // Outside of its bounds: false, and nothing changes.
    constexpr bool set(Rule rule, double value) noexcept
    {
        auto const& def = all[static_cast<std::size_t>(rule)];
        if (!(value >= def.min && value <= def.max))
            return false;
        m_values[static_cast<std::size_t>(rule)] = value;
        return true;
    }
    friend bool operator==(Rules const&, Rules const&) = default;

private:
    std::array<double, all.size()> m_values{};
};

} // namespace cm::rules
