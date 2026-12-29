// SPDX-License-Identifier: MIT
// The launch block a supervisor gives a process on its standard input (cmnode2).
#include <boost/test/unit_test.hpp>

#include <cm/link/Keys.h>
#include <cm/supervise/LaunchInfo.h>

#include <string>
#include <string_view>

using namespace cm::supervise;
using namespace cm; // link:: is cm::link (an alias would clash with POSIX link())

namespace
{

link::Fingerprint new_fingerprint()
{
    auto key = link::KeyPair::generate();
    BOOST_REQUIRE(key.has_value());
    return key->fingerprint();
}

link::Invitation local_invitation(const link::Fingerprint& key)
{
    link::Invitation invitation;
    invitation.host = "127.0.0.1";
    invitation.port = 40123;
    invitation.token = "q2Yb3cVhQ0mWb4m5xF9h1w";
    invitation.server_key = key;
    return invitation;
}

LaunchInfo sample_info()
{
    LaunchInfo info;
    info.process_id = 1042;
    info.realm = 2;
    info.profile = "tbc-continents";
    info.identities.push_back({link::ProcessKind::map, local_invitation(new_fingerprint())});
    info.login = {"192.168.1.10", 3725};
    info.store = {"pc1.lan", 3726};
    info.social = {"2001:db8::1", 3727};
    info.centre_key = new_fingerprint();
    return info;
}

// The text with `line` (a whole line, without its newline) replaced by `by`.
std::string replace_line(std::string text, std::string_view starts_with, std::string_view by)
{
    auto const at = text.find("\n" + std::string{starts_with});
    BOOST_REQUIRE(at != std::string::npos);
    auto const end = text.find('\n', at + 1);
    text.replace(at + 1, end - at - 1, by);
    return text;
}

std::string remove_line(std::string text, std::string_view starts_with)
{
    auto const at = text.find("\n" + std::string{starts_with});
    BOOST_REQUIRE(at != std::string::npos);
    auto const end = text.find('\n', at + 1);
    text.erase(at, end - at);
    return text;
}

} // namespace

BOOST_AUTO_TEST_SUITE(launch_info)

BOOST_AUTO_TEST_CASE(round_trip)
{
    auto const info = sample_info();
    auto const text = info.to_string();
    BOOST_REQUIRE_MESSAGE(text.has_value(), (text ? "" : text.error()));
    BOOST_TEST(text->starts_with("cmnode2\nprocess 1042\nrealm 2\nprofile tbc-continents\nidentity map cmlink1/"));
    BOOST_TEST(text->find("\nsocial [2001:db8::1]:3727\n") != std::string::npos);
    BOOST_TEST(text->ends_with("\n"));
    auto const parsed = LaunchInfo::parse(*text);
    BOOST_REQUIRE_MESSAGE(parsed.has_value(), (parsed.has_value() ? "" : parsed.error()));
    BOOST_TEST((*parsed == info));
    BOOST_TEST(parsed->identity(link::ProcessKind::map) != nullptr);
    BOOST_TEST(parsed->identity(link::ProcessKind::relay) == nullptr);
}

BOOST_AUTO_TEST_CASE(a_centre_service_has_no_realm_and_one_identity)
{
    auto info = sample_info();
    info.realm = 0;
    info.identities = {{link::ProcessKind::store, local_invitation(new_fingerprint())}};
    auto const text = info.to_string();
    BOOST_REQUIRE_MESSAGE(text.has_value(), (text ? "" : text.error()));
    BOOST_TEST(text->find("\nrealm ") == std::string::npos);
    BOOST_TEST((*LaunchInfo::parse(*text) == info));

    info.realm = 2;
    BOOST_TEST(!info.to_string().has_value());
    BOOST_TEST(!LaunchInfo::parse(replace_line(*text, "profile", "realm 2\nprofile store")).has_value());
    info.realm = 0;
    info.identities.push_back({link::ProcessKind::login, local_invitation(new_fingerprint())});
    BOOST_TEST(!info.to_string().has_value());
}

// Under the supervisor, one for every realm; under a node, one for a realm.
BOOST_AUTO_TEST_CASE(a_relay_or_a_map_is_of_the_centre_or_of_a_realm)
{
    auto info = sample_info();
    for (auto const kind : {link::ProcessKind::relay, link::ProcessKind::map})
        for (std::uint8_t const realm : {std::uint8_t{0}, std::uint8_t{3}})
        {
            info.identities = {{kind, local_invitation(new_fingerprint())}};
            info.realm = realm;
            auto const text = info.to_string();
            BOOST_REQUIRE(text.has_value());
            BOOST_TEST(LaunchInfo::parse(*text).has_value());
        }
}

BOOST_AUTO_TEST_CASE(two_identities_of_a_game_process)
{
    auto info = sample_info();
    info.identities.push_back({link::ProcessKind::relay, local_invitation(new_fingerprint())});
    auto const text = info.to_string();
    BOOST_REQUIRE(text.has_value());
    auto const parsed = LaunchInfo::parse(*text);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_TEST(parsed->identities.size() == 2u);
    BOOST_TEST(parsed->identity(link::ProcessKind::relay) != nullptr);

    info.identities.back().kind = link::ProcessKind::map; // twice the same kind
    BOOST_TEST(!info.to_string().has_value());
    info.identities.back().kind = link::ProcessKind::store; // a game process and a centre service
    BOOST_TEST(!info.to_string().has_value());
    auto three = *text;
    auto const relay_line = three.substr(three.find("identity relay"));
    three += relay_line.substr(0, relay_line.find('\n') + 1); // a third identity
    BOOST_TEST(!LaunchInfo::parse(three).has_value());
}

BOOST_AUTO_TEST_CASE(unknown_keys_are_kept_and_order_is_free)
{
    auto const info = sample_info();
    auto text = *info.to_string();
    // Move the first key to the end and add lines from a newer supervisor, or from the centre.
    auto const first = text.find('\n') + 1;
    auto const second = text.find('\n', first) + 1;
    auto const moved = text.substr(first, second - first);
    text.erase(first, second - first);
    text += "future_key some value\n" + moved + "service_key abc\n";
    auto const parsed = LaunchInfo::parse(text);
    BOOST_REQUIRE_MESSAGE(parsed.has_value(), (parsed.has_value() ? "" : parsed.error()));
    BOOST_TEST(parsed->process_id == info.process_id);
    BOOST_REQUIRE(parsed->extra.size() == 2u);
    BOOST_TEST(parsed->extra_value("future_key").value_or("") == "some value");
    BOOST_TEST(parsed->extra_value("service_key").value_or("") == "abc");
    BOOST_TEST(!parsed->extra_value("none").has_value());
    // Written back, after the known lines.
    auto const again = parsed->to_string();
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST(again->ends_with("future_key some value\nservice_key abc\n"));
    BOOST_TEST((*LaunchInfo::parse(*again) == *parsed));
}

BOOST_AUTO_TEST_CASE(missing_repeated_or_invalid_keys_are_refused)
{
    auto const text = *sample_info().to_string();
    for (auto const key : {"process", "profile", "identity", "login", "store", "social", "centre_key"})
    {
        auto const without = LaunchInfo::parse(remove_line(text, std::string{key} + " "));
        BOOST_TEST_INFO(key);
        BOOST_REQUIRE(!without.has_value());
    }
    BOOST_TEST(!LaunchInfo::parse(text + "realm 3\n").has_value());
    BOOST_TEST(!LaunchInfo::parse(text + "login 1.2.3.4:5\n").has_value());

    struct Case
    {
        std::string_view key;
        std::string_view line;
    };
    for (auto const& c : {Case{"process", "process 0"}, Case{"process", "process 012"},
                          Case{"process", "process -1"}, Case{"process", "process 18446744073709551616"},
                          Case{"realm", "realm 256"}, Case{"realm", "realm 0"}, Case{"profile", "profile a/b"},
                          Case{"identity", "identity map"}, Case{"identity", "identity chat cmlink1/x"},
                          Case{"identity", "identity map cmlink1/127.0.0.1:1/abc/def/ghi"},
                          Case{"login", "login pc1"}, Case{"login", "login pc1:0"}, Case{"login", "login pc1:65536"},
                          Case{"login", "login 2001:db8::1:3725"}, Case{"login", "login [pc1]:3725"},
                          Case{"login", "login pc1:3725 x"}, Case{"centre_key", "centre_key nope"}})
    {
        BOOST_TEST_INFO(c.line);
        BOOST_TEST(!LaunchInfo::parse(replace_line(text, std::string{c.key} + " ", c.line)).has_value());
    }
}

BOOST_AUTO_TEST_CASE(the_syntax)
{
    auto const text = *sample_info().to_string();
    BOOST_TEST(!LaunchInfo::parse("").has_value());
    BOOST_TEST(!LaunchInfo::parse("cmnode1\n" + text.substr(8)).has_value()); // the proof of concept's format
    BOOST_TEST(!LaunchInfo::parse(text + "novalue\n").has_value());
    BOOST_TEST(!LaunchInfo::parse(text + "key  double space\n").has_value());
    BOOST_TEST(!LaunchInfo::parse(text + "key trailing \n").has_value());
    BOOST_TEST(!LaunchInfo::parse(text + "key tab\there\n").has_value());
    BOOST_TEST(!LaunchInfo::parse(text + " leading space\n").has_value());
    BOOST_TEST(LaunchInfo::parse(text.substr(0, text.size() - 1)).has_value()); // no final newline: fine
    BOOST_TEST(!LaunchInfo::parse(text + "pad " + std::string(max_launch_block, 'x') + "\n").has_value());
}

BOOST_AUTO_TEST_CASE(an_invalid_block_is_never_written)
{
    auto info = sample_info();
    info.process_id = 0;
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.identities.clear();
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.login.host.clear();
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.store.port = 0;
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.extra.emplace_back("profile", "twice"); // a known key
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.extra.emplace_back("key", "bad\nline");
    BOOST_TEST(!info.to_string().has_value());
    info = sample_info();
    info.extra.emplace_back("big", std::string(max_launch_block, 'x'));
    BOOST_TEST(!info.to_string().has_value());
}

BOOST_AUTO_TEST_CASE(addresses)
{
    BOOST_TEST((parse_address("pc1.lan:3725") == Address{"pc1.lan", 3725}));
    BOOST_TEST((parse_address("10.0.0.5:1") == Address{"10.0.0.5", 1}));
    BOOST_TEST((parse_address("[::1]:3726") == Address{"::1", 3726}));
    BOOST_TEST(to_string(Address{"::1", 3726}) == "[::1]:3726");
    BOOST_TEST(to_string(Address{"pc1", 3725}) == "pc1:3725");
    for (auto const bad : {"", ":3725", "pc1:", "pc1", "[::1]", "[::1]3725", "::1:3725", "pc 1:3725", "a/b:1",
                           "pc1:03725", "[pc1]:3725"})
    {
        BOOST_TEST_INFO(bad);
        BOOST_TEST(!parse_address(bad).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
