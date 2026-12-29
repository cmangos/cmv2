// SPDX-License-Identifier: MIT
// A service's command table as the command line works with it, and the words of a command turned into its request.
//
// The table is either compiled in (lib/admin's generic commands, a test's), or the one a service describes in its
// reply to api.commands (cm/admin/Commands.h, describe_commands), which this file reads back into the same types.
#pragma once

#include <cm/admin/Commands.h>
#include <cm/bytes/Expected.h>

#include <boost/json/object.hpp>
#include <boost/json/value.hpp>

#include <cstddef>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::cli
{

class CommandTable
{
public:
    // A table compiled in: not copied, so it must outlive this.
    explicit CommandTable(std::span<const admin::CommandSpec> compiled) noexcept : m_commands(compiled) {}

    // The data of a reply to api.commands. Refused: anything that is not such a table (a type, a member missing).
    [[nodiscard]] static cm::expected<CommandTable, std::string> from_json(boost::json::value const& described);

    // Movable: the texts and lists the commands point to stay where they are (a deque never moves its elements, and
    // moving a container keeps them). Not copyable: a copy would point into the original.
    CommandTable(CommandTable&&) noexcept = default;
    CommandTable& operator=(CommandTable&&) noexcept = default;
    CommandTable(CommandTable const&) = delete;
    CommandTable& operator=(CommandTable const&) = delete;
    ~CommandTable() = default;

    [[nodiscard]] std::span<const admin::CommandSpec> commands() const noexcept { return m_commands; }

private:
    CommandTable() = default;
    std::string_view keep(std::string_view text);

    std::deque<std::string> m_texts;
    std::deque<std::vector<admin::Choice>> m_choices;
    std::deque<std::vector<admin::ArgSpec>> m_args;
    std::vector<admin::CommandSpec> m_owned;
    std::span<const admin::CommandSpec> m_commands;
};

// "realm.setting.set" → "realm setting set".
[[nodiscard]] std::string command_words(admin::CommandSpec const& command);

// The command the first words name ("realm setting set" → realm.setting.set), and how many words it takes;
// nothing (and 0) if none.
struct Found
{
    admin::CommandSpec const* command = nullptr;
    std::size_t words = 0;
};
[[nodiscard]] Found find_command(std::span<const admin::CommandSpec> table, std::span<const std::string> words) noexcept;

struct Invocation
{
    admin::CommandSpec const* command = nullptr;
    boost::json::object args;
    std::vector<admin::ArgSpec const*> passwords; // to ask for: the required ones not given, the others when --<name> stands alone
    admin::ArgSpec const* confirmation = nullptr; // to ask for: it cannot be undone, and --yes was not given
};

// The words of a command (its name included) → its arguments as the API takes them.
[[nodiscard]] cm::expected<Invocation, std::string> parse_invocation(
    std::span<const admin::CommandSpec> table, std::span<const std::string> words);

} // namespace cm::cli
