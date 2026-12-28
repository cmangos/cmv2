// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_app
#include <boost/test/included/unit_test.hpp>

#include "CommandLine.h"

#include <string>
#include <variant>
#include <vector>

using namespace cm::app;

namespace
{

template <class T>
T ask(std::vector<std::string> const& arguments)
{
    auto const asked = parse(arguments);
    BOOST_REQUIRE(std::holds_alternative<T>(asked));
    return std::get<T>(asked);
}

} // namespace

BOOST_AUTO_TEST_CASE(the_version_is_one_line)
{
    auto const version = ask<Answer>({"--version"});
    BOOST_TEST(version.text.starts_with("cm "));
    BOOST_TEST(version.text.find('\n') == version.text.size() - 1);
    BOOST_TEST(!version.is_error);
    BOOST_TEST(version.exit_code == 0);
}

BOOST_AUTO_TEST_CASE(help_is_given_when_asked)
{
    for (auto const& help : {ask<Answer>({"--help"}), ask<Answer>({"-h"}), ask<Answer>({"store", "--help"})})
    {
        BOOST_TEST(help.text.starts_with("usage: cm"));
        BOOST_TEST(!help.is_error);
        BOOST_TEST(help.exit_code == 0);
    }
}

BOOST_AUTO_TEST_CASE(without_a_role_it_is_the_whole_server)
{
    auto const plain = ask<RunCentre>({});
    BOOST_TEST(plain.data_dir.empty());
    BOOST_TEST(plain.log_dir.empty());
    auto const placed = ask<RunCentre>({"--data", "/srv/cm", "--logs=/var/log/cm"});
    BOOST_TEST(placed.data_dir == std::filesystem::path{"/srv/cm"});
    BOOST_TEST(placed.log_dir == std::filesystem::path{"/var/log/cm"});
}

BOOST_AUTO_TEST_CASE(with_a_role_it_is_one_service)
{
    BOOST_TEST((ask<RunService>({"login"}).kind == cm::link::ProcessKind::login));
    BOOST_TEST(!ask<RunService>({"login"}).supervised);
    auto const store = ask<RunService>({"store", "--data", "a b", "--supervised"}); // as the supervisor launches it
    BOOST_TEST((store.kind == cm::link::ProcessKind::store));
    BOOST_TEST(store.data_dir == std::filesystem::path{"a b"});
    BOOST_TEST(store.supervised);
}

BOOST_AUTO_TEST_CASE(what_is_not_understood_is_an_error_that_names_it)
{
    struct Case
    {
        std::vector<std::string> arguments;
        std::string named;
    };
    for (auto const& [arguments, named] : std::vector<Case>{{{"--fly"}, "'--fly'"}, {{"--version", "now"}, "'--version'"},
             {{"store", "login"}, "'login'"}, {{"map"}, "'map'"}, {{""}, "''"}, {{"--data"}, "--data needs"}, {{"--data="}, "--data needs"},
             {{"--logs", ""}, "--logs needs"}, {{"--data", "a", "--data", "b"}, "twice"}, {{"--supervised"}, "--supervised"},
             {{"store", "--logs", "x"}, "--logs"}})
    {
        auto const answer = ask<Answer>(arguments);
        BOOST_TEST(answer.text.contains(named), answer.text);
        BOOST_TEST(answer.is_error);
        BOOST_TEST(answer.exit_code == 2);
    }
}
