// SPDX-License-Identifier: MIT
#include "game/client/packets/World.h"

#include "game/client/Version.h"
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <ctime>

namespace cm::client
{

cm::expected<std::uint64_t, std::string> read_player_login(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_PLAYER_LOGIN: not one u64"});
    return guid;
}

std::vector<std::uint8_t> write_player_login(std::uint64_t guid)
{
    bytes::Writer w{8};
    w.u64(guid);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_login_verify_world(WorldPosition const& p)
{
    bytes::Writer w{20};
    w.u32(p.map);
    w.f32(p.x);
    w.f32(p.y);
    w.f32(p.z);
    w.f32(p.orientation);
    return std::move(w).take();
}

cm::expected<WorldPosition, std::string> read_login_verify_world(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    WorldPosition p;
    p.map = r.u32();
    p.x = r.f32();
    p.y = r.f32();
    p.z = r.f32();
    p.orientation = r.f32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_LOGIN_VERIFY_WORLD: not 20 bytes"});
    return p;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times()
{
    if (since(Expansion::wotlk))
    {
        AccountDataTimes times;
        times.now = static_cast<std::uint32_t>(
            std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
        times.slots = character_slots_told;
        return write_account_data_times(times);
    }
    // 1.12.1 and 2.4.3: one 16-byte digest per slot of account data, 8 slots; zeros: nothing kept.
    return std::vector<std::uint8_t>(128, 0);
}

std::uint32_t packed_time(std::chrono::system_clock::time_point when)
{
    auto const seconds = std::chrono::system_clock::to_time_t(when);
    std::tm local{};
#ifdef _WIN32
    if (::localtime_s(&local, &seconds) != 0)
        return 0;
#else
    if (::localtime_r(&seconds, &local) == nullptr)
        return 0;
#endif
    auto const u32 = [](int value) { return static_cast<std::uint32_t>(value); };
    return u32(local.tm_min) | (u32(local.tm_hour) << 6) | (u32(local.tm_wday) << 11) | (u32(local.tm_mday - 1) << 14) |
           (u32(local.tm_mon) << 20) | (u32(std::clamp(local.tm_year - 100, 0, 31)) << 24);
}

std::vector<std::uint8_t> write_login_set_time_speed(std::uint32_t packed, float minutes_per_second)
{
    bytes::Writer w{12};
    w.u32(packed);
    w.f32(minutes_per_second);
    if (since(Expansion::wotlk))
        w.u32(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_tutorial_flags(std::span<const std::uint8_t> bits)
{
    std::vector<std::uint8_t> out(32, 0);
    std::copy_n(bits.begin(), std::min<std::size_t>(bits.size(), out.size()), out.begin());
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_initial_spells(std::span<const std::uint32_t> spells)
{
    bool const wide = since(Expansion::wotlk);
    if (spells.size() > 0xFFFF)
        return cm::unexpected(std::string{"SMSG_INITIAL_SPELLS: too many spells"});
    bytes::Writer w{5 + 6 * spells.size()};
    w.u8(0);
    w.u16(static_cast<std::uint16_t>(spells.size()));
    for (auto const spell : spells)
    {
        if (wide)
            w.u32(spell);
        else if (spell > 0xFFFF)
            return cm::unexpected("SMSG_INITIAL_SPELLS: spell " + std::to_string(spell) + " above u16");
        else
            w.u16(static_cast<std::uint16_t>(spell));
        w.u16(0);
    }
    w.u16(0); // no cooldown
    return std::move(w).take();
}

namespace
{

constexpr std::size_t max_declined_name = 63;

// What comes before the buttons: 3.3.5a's byte, 0 at an arrival.
std::size_t action_buttons_head() noexcept
{
    return since(Expansion::wotlk) ? 1 : 0;
}

} // namespace

std::size_t action_bar_size() noexcept
{
    if (since(Expansion::wotlk))
        return 144;
    return since(Expansion::tbc) ? 132 : 120;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_empty_action_buttons()
{
    return std::vector<std::uint8_t>(action_buttons_head() + action_bar_size() * 4, 0);
}

cm::expected<std::vector<std::uint8_t>, std::string> write_action_buttons_away()
{
    constexpr std::uint8_t away = 2;
    if (before(Expansion::wotlk))
        return cm::unexpected(std::string{"SMSG_ACTION_BUTTONS: never empty in this version"});
    return std::vector<std::uint8_t>{away};
}

cm::expected<std::vector<std::uint8_t>, std::string> write_action_buttons(std::span<const ActionButton> buttons, BarTold why)
{
    auto out = write_empty_action_buttons();
    if (!out)
        return out;
    if (action_buttons_head() != 0)
        out->front() = static_cast<std::uint8_t>(why);
    for (auto const& b : buttons)
    {
        std::size_t const at = action_buttons_head() + std::size_t{b.button} * 4;
        if (at + 4 > out->size() || b.action > action_max)
            return cm::unexpected("SMSG_ACTION_BUTTONS: button " + std::to_string(b.button) + " or action " +
                                  std::to_string(b.action) + " out of the client's bar");
        auto const packed = b.action | (std::uint32_t{b.type} << 24);
        for (std::size_t i = 0; i < 4; ++i)
            (*out)[at + i] = static_cast<std::uint8_t>(packed >> (8 * i));
    }
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_talents(std::uint32_t points, std::uint8_t active,
                                                                   std::span<const TalentSpec> specs)
{
    constexpr std::size_t most_specs = 2;
    constexpr std::size_t most_talents = 255;
    if (before(Expansion::wotlk))
        return cm::unexpected(std::string{"SMSG_TALENT_UPDATE: not in this version"});
    if (specs.empty() || specs.size() > most_specs || active >= specs.size())
        return cm::unexpected("SMSG_TALENT_UPDATE: spec " + std::to_string(active) + " of " +
                              std::to_string(specs.size()));
    bytes::Writer w{512};
    w.u8(0); // the player's own
    w.u32(points);
    w.u8(static_cast<std::uint8_t>(specs.size()));
    w.u8(active);
    for (auto const& spec : specs)
    {
        if (spec.talents.size() > most_talents)
            return cm::unexpected("SMSG_TALENT_UPDATE: " + std::to_string(spec.talents.size()) + " talents");
        w.u8(static_cast<std::uint8_t>(spec.talents.size()));
        for (auto const& t : spec.talents)
        {
            w.u32(t.talent);
            w.u8(t.rank);
        }
        w.u8(static_cast<std::uint8_t>(spec.glyphs.size()));
        for (auto const glyph : spec.glyphs)
            w.u16(glyph);
    }
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_no_achievements()
{
    if (before(Expansion::wotlk))
        return cm::unexpected(std::string{"SMSG_ALL_ACHIEVEMENT_DATA: not in this version"});
    return std::vector<std::uint8_t>(8, 0xFF); // the end of each list
}

cm::expected<ActionButton, std::string> read_set_action_button(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ActionButton b;
    b.button = r.u8();
    auto const packed = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_SET_ACTION_BUTTON: not 5 bytes"});
    b.action = packed & action_max;
    b.type = static_cast<std::uint8_t>(packed >> 24);
    if (b.button >= action_bar_size())
        return cm::unexpected("CMSG_SET_ACTION_BUTTON: button " + std::to_string(b.button) + " past the bar");
    bool const known = b.type == action_type::spell || b.type == action_type::macro ||
                       b.type == action_type::character_macro || b.type == action_type::item ||
                       (b.type == action_type::equipment_set && since(Expansion::wotlk));
    if (!known || (b.type == action_type::item && b.action == 0))
        return cm::unexpected("CMSG_SET_ACTION_BUTTON: action " + std::to_string(b.action) + " of type " +
                              std::to_string(b.type));
    return b;
}

std::vector<std::uint8_t> write_set_action_button(ActionButton const& button)
{
    bytes::Writer w{5};
    w.u8(button.button);
    w.u32(button.action | (std::uint32_t{button.type} << 24));
    return std::move(w).take();
}

cm::expected<std::uint8_t, std::string> read_set_action_bar_toggles(std::span<const std::uint8_t> body)
{
    if (body.size() != 1 || (body[0] & ~all_action_bars) != 0)
        return cm::unexpected(std::string{"CMSG_SET_ACTIONBAR_TOGGLES: not one byte of the 4 bars"});
    return body[0];
}

std::vector<std::uint8_t> write_logout_response(std::uint32_t reason, bool instant)
{
    bytes::Writer w{5};
    w.u32(reason);
    w.u8(instant ? 1 : 0);
    return std::move(w).take();
}

cm::expected<std::uint64_t, std::string> read_name_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_NAME_QUERY: not one u64"});
    return guid;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_name_query_response(NameAnswer const& a)
{
    if (a.name.size() > max_character_name)
        return cm::unexpected("SMSG_NAME_QUERY_RESPONSE: the name \"" + a.name + "\" is too long");
    bool const wotlk = since(Expansion::wotlk);
    std::vector<std::uint8_t> out;
    bytes::Writer w{32 + a.name.size()};
    if (wotlk)
    {
        write_packed_guid(out, a.guid);
        if (a.name.empty())
        {
            out.push_back(1); // unknown: nothing more
            return out;
        }
        w.u8(0);
    }
    else
        w.u64(a.guid);
    w.cstring(a.name);
    w.u8(0); // no realm name (a battleground of several realms)
    for (auto const value : {a.race, a.gender, a.class_id})
        if (wotlk)
            w.u8(value);
        else
            w.u32(value);
    if (since(Expansion::tbc)) // 1.12.1 ends with the class
    {
        bool const declined = a.declined_names.size() == 5 && !a.declined_names.front().empty();
        w.u8(declined ? 1 : 0);
        if (declined)
            for (auto const& name : a.declined_names)
                w.cstring(fit(name, max_declined_name));
    }
    if (!w.ok())
        return cm::unexpected(std::string{"SMSG_NAME_QUERY_RESPONSE: the name cannot be written"});
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
    return out;
}

std::vector<std::uint8_t> write_invalidate_player(std::uint64_t guid)
{
    bytes::Writer w{8};
    w.u64(guid);
    return std::move(w).take();
}

cm::expected<NameAnswer, std::string> read_name_query_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    NameAnswer a;
    bool const wotlk = since(Expansion::wotlk);
    if (wotlk)
    {
        a.guid = read_packed_guid(r);
        if (r.u8() != 0) // unknown
        {
            if (!r.ok() || !r.at_end())
                return cm::unexpected(std::string{"SMSG_NAME_QUERY_RESPONSE: not as written"});
            return a;
        }
    }
    else
        a.guid = r.u64();
    a.name = std::string{r.cstring(max_character_name)};
    r.cstring(max_character_name);
    for (auto* const value : {&a.race, &a.gender, &a.class_id})
        *value = wotlk ? r.u8() : static_cast<std::uint8_t>(r.u32());
    if (since(Expansion::tbc) && r.u8() != 0)
        for (int i = 0; i < 5; ++i)
            a.declined_names.emplace_back(r.cstring(max_declined_name));
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_NAME_QUERY_RESPONSE: not as written"});
    return a;
}

} // namespace cm::client
