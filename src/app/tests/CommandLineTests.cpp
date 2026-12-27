// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_app
#include <boost/test/included/unit_test.hpp>

#include "CommandLine.h"

#include <initializer_list>
#include <string_view>
#include <vector>

namespace
{

cm::app::Answer ask(std::initializer_list<std::string_view> arguments)
{
    return cm::app::answer(std::vector<std::string_view>{arguments});
}

} // namespace

BOOST_AUTO_TEST_CASE(the_version_is_one_line)
{
    auto const version = ask({"--version"});
    BOOST_TEST(version.text.starts_with("cm "));
    BOOST_TEST(version.text.find('\n') == version.text.size() - 1);
    BOOST_TEST(!version.is_error);
    BOOST_TEST(version.exit_code == 0);
}

BOOST_AUTO_TEST_CASE(help_is_given_when_asked_or_when_nothing_is)
{
    for (auto const& help : {ask({}), ask({"--help"}), ask({"-h"})})
    {
        BOOST_TEST(help.text.starts_with("usage: cm"));
        BOOST_TEST(!help.is_error);
        BOOST_TEST(help.exit_code == 0);
    }
}

BOOST_AUTO_TEST_CASE(what_is_not_understood_is_an_error_that_names_it)
{
    auto const unknown = ask({"--fly"});
    BOOST_TEST(unknown.text.find("'--fly'") != std::string::npos);
    BOOST_TEST(unknown.is_error);
    BOOST_TEST(unknown.exit_code == 2);

    auto const extra = ask({"--version", "now"});
    BOOST_TEST(extra.text.find("'now'") != std::string::npos);
    BOOST_TEST(extra.is_error);
    BOOST_TEST(extra.exit_code == 2);
}
