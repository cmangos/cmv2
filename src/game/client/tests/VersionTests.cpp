// SPDX-License-Identifier: MIT
// The process's version, played for every version in one program (each case under testing::ScopedVersion): since,
// before, has; set once; an error when read unset; the tables of the process; the handlers registered under their
// version's branch, and a name absent from the version refused.
#include "game/client/Handlers.h"
#include "game/client/Version.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <csignal>
#include <cstdio>
#include <functional>
#include <string>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace cm::client;
using testing::ScopedVersion;

namespace
{
int index_of(Expansion expansion)
{
    return static_cast<int>(expansion);
}
} // namespace

BOOST_AUTO_TEST_SUITE(version)

BOOST_AUTO_TEST_CASE(since_and_before_are_an_order)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            BOOST_TEST(since(Expansion::classic));
            BOOST_TEST(since(Expansion::tbc) == (index_of(version) >= 1));
            BOOST_TEST(since(Expansion::wotlk) == (index_of(version) >= 2));
            BOOST_TEST(!before(Expansion::classic));
            BOOST_TEST(before(Expansion::tbc) == (index_of(version) < 1));
            BOOST_TEST(before(Expansion::wotlk) == (index_of(version) < 2));
        }
    }
}

BOOST_AUTO_TEST_CASE(has_reads_the_novelties)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            BOOST_TEST(has(Feature::arena) == (index_of(version) >= 1));
            BOOST_TEST(has(Feature::flight) == (index_of(version) >= 1));
            BOOST_TEST(has(Feature::vehicles) == (index_of(version) >= 2));
            BOOST_TEST(has(Feature::achievements) == (index_of(version) >= 2));
        }
    }
}

BOOST_AUTO_TEST_CASE(the_version_is_set_once)
{
    ScopedVersion unset{std::nullopt};
    BOOST_TEST(!version_is_set());
    BOOST_TEST(!set_version(static_cast<Expansion>(cm::link::expansion_count)).has_value()); // not a version
    BOOST_TEST(!version_is_set());
    BOOST_TEST(set_version(Expansion::tbc).has_value());
    BOOST_TEST(version_is_set());
    BOOST_TEST(has(Feature::arena));
    // Never again, not even to the same value.
    auto const again = set_version(Expansion::wotlk);
    BOOST_TEST_REQUIRE(!again.has_value());
    BOOST_TEST(again.error().find("already tbc") != std::string::npos, again.error());
    BOOST_TEST(!set_version(Expansion::tbc).has_value());
    BOOST_TEST(!has(Feature::vehicles));
}

#ifndef _WIN32 // fork
BOOST_AUTO_TEST_CASE(reading_it_unset_stops_the_process_clearly)
{
    // In a child: since() before set_version writes why on stderr and aborts.
    int pipe_ends[2];
    BOOST_TEST_REQUIRE(::pipe(pipe_ends) == 0);
    auto const child = ::fork();
    BOOST_TEST_REQUIRE(child >= 0);
    if (child == 0)
    {
        ::dup2(pipe_ends[1], STDERR_FILENO);
        ::close(pipe_ends[0]);
        std::signal(SIGABRT, SIG_DFL); // not Boost.Test's handler: the child must end on the abort
        ScopedVersion unset{std::nullopt};
        auto const answer = since(Expansion::tbc);
        ::_exit(answer ? 3 : 4); // never reached
    }
    ::close(pipe_ends[1]);
    std::string said;
    char buffer[256];
    for (ssize_t got = 0; (got = ::read(pipe_ends[0], buffer, sizeof buffer)) > 0;)
        said.append(buffer, static_cast<std::size_t>(got));
    ::close(pipe_ends[0]);
    int status = 0;
    BOOST_TEST_REQUIRE(::waitpid(child, &status, 0) == child);
    BOOST_TEST((WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT), "status " << status << ": " << said);
    BOOST_TEST(said.find("read before it was set") != std::string::npos, said);
    BOOST_TEST(said.find("cm::client::set_version") != std::string::npos, said);
}
#endif

BOOST_AUTO_TEST_CASE(the_tables_of_the_process)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            BOOST_TEST(present(Opcode::SMSG_AUTH_RESPONSE));
            BOOST_TEST((wire(Opcode::SMSG_AUTH_RESPONSE) == wire(version, Opcode::SMSG_AUTH_RESPONSE)));
            BOOST_TEST((find_opcode(0x1EE) == Opcode::SMSG_AUTH_RESPONSE));
            BOOST_TEST(present(Opcode::CMSG_ARENA_TEAM_ROSTER) == has(Feature::arena));
            BOOST_TEST((wire(ChatType::CHAT_MSG_SAY) == wire(version, ChatType::CHAT_MSG_SAY)));
            BOOST_TEST((find_chat_type(*wire(ChatType::CHAT_MSG_SAY)) == ChatType::CHAT_MSG_SAY));
            BOOST_TEST((slot(Field::UNIT_FIELD_HEALTH) == slot(version, Field::UNIT_FIELD_HEALTH)));
            BOOST_TEST(present(Field::UNIT_FIELD_HEALTH));
        }
    }
}

BOOST_AUTO_TEST_CASE(a_handler_is_registered_under_its_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            int called = 0;
            HandlerTable<std::function<void()>> table;
            BOOST_TEST(table.on(Opcode::CMSG_PING, [&] { ++called; }).has_value());
            // Written once for every version: only where the opcode exists.
            if (has(Feature::arena))
                BOOST_TEST(table.on(Opcode::CMSG_ARENA_TEAM_ROSTER, [&] { called += 10; }).has_value());

            auto const* ping = table.find(*wire(Opcode::CMSG_PING));
            BOOST_TEST_REQUIRE(ping != nullptr);
            (*ping)();
            BOOST_TEST(called == 1);

            auto const* roster = table.find(0x34D);
            BOOST_TEST((roster != nullptr) == has(Feature::arena));
            BOOST_TEST(table.find(*wire(Opcode::SMSG_AUTH_RESPONSE)) == nullptr); // a name nothing handles
            BOOST_TEST(table.find(0xFFFE) == nullptr);                            // a number the version lacks
        }
    }
}

BOOST_AUTO_TEST_CASE(a_name_absent_from_the_version_is_refused)
{
    ScopedVersion scope{Expansion::classic};
    HandlerTable<std::function<void()>> table;
    auto const refused = table.on(Opcode::CMSG_ARENA_TEAM_ROSTER, [] {});
    BOOST_TEST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().find("CMSG_ARENA_TEAM_ROSTER is not in classic") != std::string::npos, refused.error());
    BOOST_TEST(table.find(0x34D) == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()
