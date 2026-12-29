// SPDX-License-Identifier: MIT
// What the administration page expects of an answer, read in its own source: an interface of a .ts file, one member a line. So the
// two sides, in two languages, cannot drift apart without a test that says so.
//
//   BOOST_TEST(cm::test::keys_of(answer) == cm::test::members_of(CM_PAGE_TYPES, "Player"));
#pragma once

#include <boost/json/object.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <string_view>

namespace cm::test
{

// {"id", "name"}; one that may lack keeps its mark: "redo?". Empty: there is no such interface.
[[nodiscard]] inline std::set<std::string> members_of(std::filesystem::path const& file, std::string_view name)
{
    std::set<std::string> out;
    std::ifstream in{file};
    bool inside = false;
    for (std::string line; std::getline(in, line);)
    {
        if (line.starts_with("export interface " + std::string{name} + " {"))
            inside = true;
        else if (inside && line.starts_with('}'))
            break;
        else if (auto const from = line.find_first_not_of(' '), to = line.find(':'); inside && from != std::string::npos && to != std::string::npos)
            out.insert(line.substr(from, to - from));
    }
    return out;
}

[[nodiscard]] inline std::set<std::string> keys_of(boost::json::object const& answer)
{
    std::set<std::string> out;
    for (auto const& one : answer)
        out.emplace(one.key());
    return out;
}

} // namespace cm::test
