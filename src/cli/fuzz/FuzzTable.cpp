// SPDX-License-Identifier: MIT
// What a service says of its commands (its reply to api.commands), read back by the command line, then words parsed
// against it: never a crash; a table that is read describes itself back the same way; every request built from it
// encodes to one line.
//
// Input: a JSON text, then a NUL byte, then words separated by spaces.
#include "cli/Table.h"

#include <cm/admin/Envelope.h>

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(std::uint8_t const* data, std::size_t size)
{
    std::string_view const input{reinterpret_cast<char const*>(data), size};
    auto const split = input.find('\0');
    auto const text = input.substr(0, split);
    auto const rest = split == std::string_view::npos ? std::string_view{} : input.substr(split + 1);

    boost::system::error_code ec;
    boost::json::parse_options options;
    options.max_depth = 16;
    auto const value = boost::json::parse(text, ec, {}, options);
    if (ec)
        return 0;
    auto const table = cm::cli::CommandTable::from_json(value);
    if (!table)
        return 0;

    // Read back, described again: the same.
    auto const described = cm::admin::describe_commands(table->commands());
    auto const again = cm::cli::CommandTable::from_json(described);
    if (!again || boost::json::serialize(cm::admin::describe_commands(again->commands())) !=
                      boost::json::serialize(described))
        std::abort();

    std::vector<std::string> words;
    for (auto remaining = rest; !remaining.empty();)
    {
        auto const space = remaining.find(' ');
        words.emplace_back(remaining.substr(0, space));
        if (space == std::string_view::npos)
            break;
        remaining.remove_prefix(space + 1);
    }
    auto const invocation = cm::cli::parse_invocation(table->commands(), words);
    if (invocation)
    {
        auto const line = cm::admin::encode_request(
            cm::admin::Request{1, std::string{invocation->command->name}, invocation->args});
        if (line.empty() || line.back() != '\n' || line.find('\n') != line.size() - 1)
            std::abort();
    }
    return 0;
}
