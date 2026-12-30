// SPDX-License-Identifier: MIT
// What a game master types in the chat: `.gps`, `.name what follows`. Each belongs to a subject, which adds it in one line (Subjects.h). Each
// use is a line of the log, with its words, whose it is and where it stands: a command that takes a secret must not be made. To a player, the
// line is a line like any other; to who may not, there is no such command.
//
// The beginning of a name is enough when no other command that one may use begins so: `.dist` for `.distance`. When several do, none is run:
// they are listed, one a line.
#pragma once

#include "map/world/Entities.h"

#include <charconv>
#include <cmath>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cm::map::world
{

class MapCopy;

inline constexpr std::uint8_t game_master = 2; // of the security of an account

// What follows the name, word by word.
class Arguments
{
public:
    explicit Arguments(std::string_view text) : m_rest(text) {}

    std::string_view word(); // empty: no more
    // The next word, a number and nothing else: else nothing, and the word is read all the same.
    template <class T>
    std::optional<T> number()
    {
        auto const text = word();
        T value{};
        if constexpr (std::is_floating_point_v<T>)
        {
            std::istringstream in{std::string{text}}; // from_chars has no reals everywhere
            in.imbue(std::locale::classic());
            in >> std::noskipws >> value;
            if (in.fail() || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value))
                return std::nullopt;
        }
        else
        {
            auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end != text.data() + text.size())
                return std::nullopt;
        }
        return value;
    }
    [[nodiscard]] std::string_view rest(); // all of it, without the spaces around

private:
    std::string_view m_rest;
};

// The player of that name, as it is typed, and the map it is on; nullptr: nobody of that name plays.
[[nodiscard]] std::pair<MapCopy*, entt::entity> player_named(MapCopy const& m, std::string_view name);

struct Command
{
    std::string_view name; // in small letters
    void (*run)(MapCopy&, entt::entity who, Arguments&) = nullptr;
    std::uint8_t security = game_master;
};

class Commands
{
public:
    void add(Command const& command); // throws std::logic_error when there is one of this name
    // The line, with its first sign.
    void run(MapCopy& m, entt::entity who, std::string_view line) const;

private:
    std::map<std::string_view, Command> m_all;
};

} // namespace cm::map::world
