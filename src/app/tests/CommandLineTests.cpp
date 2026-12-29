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

BOOST_AUTO_TEST_CASE(help_is_a_command)
{
    using Words = std::vector<std::string>;
    BOOST_TEST(ask<RunCommand>({"--help"}).words == Words{"--help"});
    BOOST_TEST(ask<RunCommand>({"-h"}).words == Words{"-h"});
    BOOST_TEST(ask<RunCommand>({"help", "log"}).words == (Words{"help", "log"}));
    BOOST_TEST(ask<RunCommand>({"store", "--help"}).words == (Words{"store", "--help"}));
    BOOST_TEST(ask<RunCommand>({"login", "--help"}).words == (Words{"login", "--help"}));
}

BOOST_AUTO_TEST_CASE(a_command_keeps_its_words_and_gives_its_options)
{
    using Words = std::vector<std::string>;
    auto const restart = ask<RunCommand>({"--data=a", "service", "restart", "store", "--json"});
    BOOST_TEST(restart.words == (Words{"service", "restart", "store"}));
    BOOST_TEST(restart.data_dir == std::filesystem::path{"a"});
    BOOST_TEST(restart.json);
    BOOST_TEST(!restart.service.has_value());
    auto const settings = ask<RunCommand>({"setting", "set", "x", "--service", "social", "--", "--json", "--data"});
    BOOST_TEST((settings.service == cm::admin::Service::social));
    BOOST_TEST((ask<RunService>({"web", "--supervised"}).kind == cm::link::ProcessKind::web));
    BOOST_TEST(ask<RunCommand>({"web", "account", "list"}).words.size() == 3U);
    BOOST_TEST(settings.words == (Words{"setting", "set", "x", "--", "--json", "--data"}));
    BOOST_TEST(!settings.json);
    // The store alone is the service; with a word more, a command of its domain.
    BOOST_TEST(ask<RunCommand>({"store", "leases"}).words == (Words{"store", "leases"}));
    BOOST_TEST(ask<RunCommand>({"log", "level", "store", "debug", "--for", "5m"}).words.size() == 6U);
    BOOST_TEST(ask<RunCommand>({"stop"}).words == Words{"stop"});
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
             {{"login", "store"}, "'store'"}, {{"maps"}, "'maps'"}, {{""}, "''"}, {{"--data"}, "--data needs"}, {{"--data="}, "--data needs"},
             {{"--logs", ""}, "--logs needs"}, {{"--data", "a", "--data", "b"}, "twice"}, {{"--supervised"}, "--supervised"},
             {{"store", "--logs", "x"}, "--logs"},
             {{"status", "--logs", "x"}, "--logs"}, {{"status", "--supervised"}, "--supervised"}, {{"--json"}, "--json"},
             {{"store", "--json"}, "--json"}, {{"--service", "login"}, "--service"}, {{"status", "--service", "node"}, "'node'"},
             {{"status", "--service"}, "--service needs"}, {{"--", "status"}, "'--'"}})
    {
        auto const answer = ask<Answer>(arguments);
        BOOST_TEST(answer.text.contains(named), answer.text);
        BOOST_TEST(answer.is_error);
        BOOST_TEST(answer.exit_code == 2);
    }
}
