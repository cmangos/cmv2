// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include <cm/bytes/Writer.h>
#include <cm/link/Codec.h>
#include <cm/link/Frame.h>
#include <cm/link/Messages.h>
#include <cm/link/Registry.h>
#include <cm/link/Text.h>
#include <cm/link/Version.h>

#include <boost/core/demangle.hpp>
#include <boost/pfr.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

using namespace cm::link;

namespace
{

template <class T>
inline constexpr bool is_vector = false;
template <class T>
inline constexpr bool is_vector<std::vector<T>> = true;
template <class T>
inline constexpr bool is_std_array = false;
template <class T, std::size_t N>
inline constexpr bool is_std_array<std::array<T, N>> = true;
template <class T>
inline constexpr bool is_optional = false;
template <class T>
inline constexpr bool is_optional<std::optional<T>> = true;

// Sets every member of a payload, recursively, to a value that is not its default and is within every limit. Boost.PFR
// walks the struct's members, not fields(): a member that fields() forgets does not survive the round trip.
class Filler
{
public:
    template <class T>
    void fill(T& value)
    {
        if constexpr (std::is_same_v<T, msg::NamingRules>)
            value = msg::NamingRules{3, 11, msg::alphabet::basic_latin}; // the maximum is bound by the minimum
        else if constexpr (std::is_same_v<T, std::string>)
            value = "s" + std::to_string(next());
        else if constexpr (std::is_same_v<T, bool>)
            value = true;
        else if constexpr (std::is_enum_v<T>)
            value = static_cast<T>(1); // every enum of the link has at least two values
        else if constexpr (std::is_floating_point_v<T>)
            value = static_cast<T>(next()) + T{0.5};
        else if constexpr (std::is_integral_v<T>)
            value = static_cast<T>(next() % 3 + 1); // 1 to 3: within every range (security 0-3, realm 1-255)
        else if constexpr (is_vector<T>)
        {
            value.resize(2);
            for (auto& element : value)
                fill(element);
        }
        else if constexpr (is_std_array<T>)
        {
            for (auto& element : value)
                fill(element);
        }
        else if constexpr (is_optional<T>) // a nullable column of the rows (msg/gen/)
            fill(value.emplace());
        else
            boost::pfr::for_each_field(value, [this](auto& field) { this->fill(field); });
    }

private:
    unsigned next() noexcept { return ++m_counter; }

    unsigned m_counter = 0;
};

template <class T>
T filled()
{
    T value{};
    Filler{}.fill(value);
    return value;
}

// A value of each payload with every field set, so that a field forgotten in fields() shows up: written by hand for
// the first messages, filled automatically for the others.
template <class T>
T sample()
{
    return filled<T>();
}

template <>
msg::Hello sample()
{
    return {protocol_version, "cm_node 0.1.0 (a1b2c3d)", "q2Yb3cVhQ0mWb4m5xF9h1w", "pc2"};
}
template <>
msg::Welcome sample()
{
    return {protocol_version, "cm_auth 0.1.0", 1000, PeerRole::login, "pc1", 42, PeerRole::node};
}
template <>
msg::Greeting sample()
{
    return {protocol_version, "cm_map 0.1.0 (a1b2c3d)"};
}
template <>
msg::Heartbeat sample()
{
    return {0x0102030405060708ull, 0x1112131415161718ull, 0x21222324u};
}
template <>
msg::Goodbye sample()
{
    return {GoodbyeReason::revoked, "key revoked by the admin"};
}
template <>
msg::Error sample()
{
    return {Errc::enrol_refused, "token already used"};
}
template <>
msg::DurableAck sample()
{
    return {{{42, 7, 41}, {0x7FFFFFFF, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFu}}};
}
template <>
msg::WriteRefused sample()
{
    return {42, 7, 44, WriteRefusal::gap, 42, "seq 43 missing"};
}
template <>
msg::CommandAck sample()
{
    return {0x0102030405060708ull, CommandResult::refused, 3, 4242, "not now"};
}
template <>
msg::NodeHello sample()
{
    msg::NodeHello hello;
    hello.hostname = "pc2.lan";
    hello.os = "Debian 13";
    hello.public_address = "pc2.example.org";
    hello.resources = {16, 65536, 32000};
    hello.data = {{Expansion::tbc, "2026103101-B000.0002.0001"}, {Expansion::wotlk, "2026103101-C000.0001.0001"}};
    hello.profiles = {{"tbc-all", ProcessKind::map, Expansion::tbc, {true, 0, {}}, 0},
                      {"wotlk-bg", ProcessKind::map, Expansion::wotlk,
                       {false, map_types::battleground | map_types::arena, {489, 529}}, 0},
                      {"tbc-relay", ProcessKind::relay, Expansion::tbc, {}, 8085}};
    msg::ProcessKey key{ProcessKind::map, {}};
    key.key.fill(0x5A);
    hello.running = {{11, "tbc-all", 2, 4242, {key}}};
    return hello;
}
template <>
msg::NodeWelcome sample()
{
    msg::NodeWelcome welcome{42, {{"", 3725}, {"pc1.lan", 3726}, {"[2001:db8::1]", 3727}, {}}};
    welcome.directory.centre_key.fill(0xC3);
    return welcome;
}
template <>
msg::ProcessStart sample()
{
    return {0x0102030405060708ull, 11, "tbc-all", 2};
}
template <>
msg::ProcessStop sample()
{
    return {7, 11, StopMode::kill, 5000};
}
template <>
msg::ProcessStatus sample()
{
    msg::ProcessStatus status{11, ProcessState::crashed, NotReadyCause::stuck, 4242, -11, 23800, true, {}, "killed"};
    msg::ProcessKey map{ProcessKind::map, {}};
    map.key.fill(0xA5);
    msg::ProcessKey relay{ProcessKind::relay, {}};
    relay.key.fill(0x5A);
    status.keys = {map, relay};
    return status;
}

template <class... T, class F>
void for_each_payload(TypeList<T...>, F&& f)
{
    // A list, and no fold: Clang nests one no deeper than 256.
    [[maybe_unused]] std::array<bool, sizeof...(T)> const each{(f(std::type_identity<T>{}), true)...};
}

} // namespace

BOOST_AUTO_TEST_SUITE(messages)

BOOST_AUTO_TEST_CASE(every_payload_round_trips)
{
    for_each_payload(AllPayloads{}, []<class T>(std::type_identity<T>) {
        auto const original = sample<T>();
        auto const bytes = encode(original);
        BOOST_REQUIRE(bytes.has_value());
        auto const decoded = decode<T>(*bytes);
        BOOST_REQUIRE(decoded.has_value());
        BOOST_TEST((*decoded == original));
        auto const again = encode(*decoded);
        BOOST_REQUIRE(again.has_value());
        BOOST_TEST((*again == *bytes)); // canonical form
    });
}

BOOST_AUTO_TEST_CASE(every_member_is_encoded)
{
    for_each_payload(AllPayloads{}, []<class T>(std::type_identity<T>) {
        auto const original = filled<T>();
        if constexpr (boost::pfr::tuple_size_v<T> > 0)
            BOOST_TEST(!(original == T{})); // the filler reached the members
        auto const bytes = encode(original);
        BOOST_REQUIRE(bytes.has_value());
        auto const decoded = decode<T>(*bytes);
        BOOST_REQUIRE(decoded.has_value());
        BOOST_TEST_INFO(boost::core::demangle(typeid(T).name()));
        BOOST_TEST((*decoded == original));
    });
}

BOOST_AUTO_TEST_CASE(opcodes_are_unique_and_named)
{
    std::set<std::uint16_t> seen;
    for_each_payload(AllPayloads{}, [&seen]<class T>(std::type_identity<T>) {
        if constexpr (Request<T> || Notification<T>)
        {
            BOOST_TEST_INFO(boost::core::demangle(typeid(T).name()));
            BOOST_TEST(seen.insert(raw(T::opcode)).second);
            BOOST_TEST(to_string(T::opcode) != "unknown");
        }
    });
    // Control 7, supervision 4 (+ 2: the log level orders 0x0106, 0x0107), realm and store 22, social 9: update when adding one. Store in rows: 5, the
    // blocks they replaced retired: -5. Social channels: 2. Sessions, 0x0Axx: 6. Placement
    //: EnterWorld, and 0x0B01-0x0B03, 0x0B07, 0x0B09, 0x0B0A: 7. Social mirrors, 0x18xx (chat-2e): 3.
    // The mail (courrier-2f): 0x1301-0x1307, Notice 0x1402, ItemText 0x1707: 9. Guilds (guildes-3a): GuildEdit 0x1802,
    // GuildLogQuery 0x1803, GuildCommand 0x2006, GuildEvent 0x2087: 4. The auction house (hv-3a): 0x1310-0x1315, its
    // mirror 0x1510-0x1512: 9. Contacts, who and notices (social-3a): 0x2003, 0x2004, 0x2084, 0x2085, 0x208C, 0x208D,
    // 0x2202, 0x1810, 0x1811, 0x1890: 10. Groups (groupes-3b): GroupEdit 0x1820, GroupCommand 0x2005, GroupEvent
    // 0x2086, GroupMemberStats 0x2201: 4. The guild bank and the charters (guildes-3b): 0x1320-0x1326, 0x1330-0x1333,
    // 0x1520: 12. Client data, tutorials and GM tickets (compte-3b): 0x1705, 0x1706, 0x170A, 0x170B, 0x1640-0x1642,
    // 0x1850: 8. Following the lines: LogFollow 0x0108, LogLines 0x0109: 2. The name of any character:
    // NameQuery 0x1650: 1. The channels' game data: SocialGameData 0x2105: 1. The relay's realms and doors: 0x0A08, 0x0A09: 2.
    // Playing: 0x0D01, 0x0D02, 0x0D10-0x0D14: 7. Who plays through a relay: 0x200B, 0x200C: 2. The guild of a player: 0x2106: 1.
    // Its account, to its map: 0x0D15: 1. An account erased: 0x0C05: 1. Its group, its subgroup, whether it leads it: 0x2107: 1.
    // Renamed: 0x0D16: 1. The dungeon finder: 0x2007, 0x2088: 2.
    // The calendar: 0x1830, 0x2008, 0x2089: 3. The rules of a realm: 0x0B0B: 1. What waits in a mailbox: 0x1308: 1.
    BOOST_TEST(seen.size() == 42u + 2u + 6u + 7u + 3u + 9u + 4u + 9u + 10u + 4u + 12u + 8u + 2u + 2u + 1u + 1u + 2u + 2u + 7u + 2u + 1u + 1u + 1u + 1u + 1u + 2u + 3u + 1u + 1u);
    BOOST_TEST(registered_messages.size() == seen.size());
}

// The registry: sorted, unique, named from the types, each message with its class and priority.
BOOST_AUTO_TEST_CASE(the_registry_names_and_classifies_every_message)
{
    static_assert(std::ranges::is_sorted(registered_messages, {}, &MessageInfo::opcode));
    for (std::size_t i = 1; i < registered_messages.size(); ++i)
        BOOST_TEST(raw(registered_messages[i - 1].opcode) < raw(registered_messages[i].opcode));
    BOOST_TEST(to_string(Opcode::hello) == "Hello");
    BOOST_TEST(to_string(Opcode::durable_ack) == "DurableAck");
    BOOST_TEST(to_string(Opcode::write_refused) == "WriteRefused");
    BOOST_TEST(to_string(Opcode::command_ack) == "CommandAck");
    BOOST_TEST(to_string(msg::PeerRegistry::opcode) == "PeerRegistry");
    BOOST_TEST(to_string(static_cast<Opcode>(0x0301)) == "unknown"); // the proof of concept's range: retired
    BOOST_TEST(to_string(static_cast<Opcode>(0x0009)) == "unknown");
    BOOST_TEST(message_name<msg::NodeHello>() == "NodeHello");
    BOOST_TEST(type_name<msg::DurableAckEntry>() == "DurableAckEntry");

    auto const* ack = find_message(Opcode::durable_ack);
    BOOST_REQUIRE(ack != nullptr);
    BOOST_TEST((ack->message_class == MessageClass::durable_numbered));
    BOOST_TEST((ack->priority == Priority::p1));
    BOOST_TEST(!ack->request);
    BOOST_TEST((find_message(Opcode::command_ack)->priority == Priority::p0));
    BOOST_TEST((find_message(Opcode::hello)->priority == Priority::p0));
    BOOST_TEST(find_message(Opcode::hello)->request);
    BOOST_TEST((find_message(msg::NodeHello::opcode)->message_class == MessageClass::resync));
    BOOST_TEST((find_message(msg::ProcessStop::opcode)->priority == Priority::p0)); // a command
    BOOST_TEST(to_string(msg::ProcessStatus::opcode) == "ProcessStatus");
    BOOST_TEST((find_message(msg::LeaseReserve::opcode)->priority == default_priority(MessageClass::durable_keyed)));
    BOOST_TEST((find_message(msg::HolderOf::opcode)->priority == default_priority(MessageClass::read)));
    BOOST_TEST(find_message(static_cast<Opcode>(0x0009)) == nullptr);

    static_assert(priority_of<msg::Heartbeat>() == Priority::p0);
    static_assert(priority_of<msg::WriteRefused>() == Priority::p1);
    static_assert(priority_of<msg::ProcessDead>() == Priority::p0); // a command
    static_assert(priority_of<msg::ProcessStatus>() == Priority::p2);
    static_assert(default_priority(MessageClass::stream) == Priority::p2);
}

BOOST_AUTO_TEST_CASE(floats_are_finite)
{
    for (float const bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()})
    {
        msg::Position position;
        position.x = bad;
        auto const encoded = encode(position);
        BOOST_REQUIRE(!encoded.has_value());
        BOOST_TEST((encoded.error() == CodecError::invalid_value));

        cm::bytes::Writer w;
        w.u32(0);
        w.u32(0);
        w.u32(0);
        w.f32(bad);
        auto const decoded = decode<msg::Position>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    msg::Position negative_zero;
    negative_zero.x = -0.0f;
    auto const zero = encode(negative_zero);
    BOOST_REQUIRE(zero.has_value());
    auto const back = decode<msg::Position>(*zero);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(std::signbit(back->x)); // bit for bit
}

BOOST_AUTO_TEST_CASE(every_prefix_is_truncated_and_extra_bytes_are_refused)
{
    for_each_payload(AllPayloads{}, []<class T>(std::type_identity<T>) {
        auto const bytes = *encode(sample<T>());
        for (std::size_t size = 0; size < bytes.size(); ++size)
        {
            auto const decoded = decode<T>(std::span{bytes}.first(size));
            BOOST_REQUIRE(!decoded.has_value());
            BOOST_TEST((decoded.error() == CodecError::truncated));
        }
        auto longer = bytes;
        longer.push_back(0);
        auto const decoded = decode<T>(longer);
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::trailing_bytes));
    });
}

BOOST_AUTO_TEST_CASE(strings_above_their_limit)
{
    msg::Hello hello{protocol_version, "cm_node", "token", std::string(limits::name + 1, 'x')};
    auto const encoded = encode(hello);
    BOOST_REQUIRE(!encoded.has_value());
    BOOST_TEST((encoded.error() == CodecError::too_long));

    cm::bytes::Writer w;
    w.u16(protocol_version);
    w.string_u16("cm_node");
    w.string_u16("token");
    w.string_u16(std::string(limits::name + 1, 'x'));
    auto const decoded = decode<msg::Hello>(w.view());
    BOOST_REQUIRE(!decoded.has_value());
    BOOST_TEST((decoded.error() == CodecError::too_long));
}

// Every string field is UTF-8 without NUL: the names, patterns and reasons end in C APIs of the cores.
BOOST_AUTO_TEST_CASE(strings_are_utf8_without_nul)
{
    using namespace std::string_literals;
    using namespace std::string_view_literals;
    for (auto const& good : {""s, "abc"s, "\xc3\xa9t\xc3\xa9"s, "\xe2\x82\xac"s, "\xf0\x9f\x98\x80"s, "\xed\x9f\xbf"s,
                             "\xf4\x8f\xbf\xbf"s, "line\nnext\ttab"s})
    {
        BOOST_TEST_INFO(good);
        BOOST_TEST(is_valid_text(good));
        auto const encoded = encode(msg::ServiceAddress{good, 1});
        BOOST_TEST(encoded.has_value());
    }
    for (auto const& bad : {"a\0b"s, "\0"s, "\xc3"s, "\xc3("s, "\x80"s, "\xc0\xaf"s, "\xe0\x80\xaf"s, "\xed\xa0\x80"s,
                            "\xf4\x90\x80\x80"s, "\xf5\x80\x80\x80"s, "\xff"s, "\xf0\x9f\x98"s})
    {
        BOOST_TEST_INFO(bad);
        BOOST_TEST(!is_valid_text(bad));
        auto const encoded = encode(msg::ServiceAddress{bad, 1});
        BOOST_REQUIRE(!encoded.has_value());
        BOOST_TEST((encoded.error() == CodecError::invalid_text));

        cm::bytes::Writer w;
        w.string_u16(bad);
        w.u16(1);
        auto const decoded = decode<msg::ServiceAddress>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_text));
    }
    // Free text is repaired, and cut on a character boundary.
    BOOST_TEST(sanitize_text("a\0b\xff" "c"sv, 64) == "a?b?c");
    BOOST_TEST(sanitize_text("\xc3\xa9\xc3\xa9", 3) == "\xc3\xa9");
    BOOST_TEST(sanitize_text("abcdef", 4) == "abcd");
    BOOST_TEST(is_valid_text(sanitize_text("\xe2\x82\xac\xe2\x82", 64)));
}

// Integers with a range: security 0-3, realm ids 1-255 (0 only where it means "unknown").
BOOST_AUTO_TEST_CASE(integers_out_of_their_range)
{
    BOOST_TEST(!encode(msg::SessionEntry{1, 1, 1, 4, Expansion::tbc, "tbc"}).has_value());
    BOOST_TEST(encode(msg::SessionEntry{1, 1, 1, 3, Expansion::tbc, "tbc"}).has_value());
    {
        cm::bytes::Writer w;
        w.u64(1);
        w.u64(1);
        w.u32(1);
        w.u8(4);
        auto const decoded = decode<msg::SessionEntry>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    for (std::uint32_t const realm : {0u, 256u, 0xFFFFFFFFu})
    {
        msg::ProcessStart start{1, 1, "tbc", realm};
        BOOST_TEST_INFO(realm);
        BOOST_TEST(!encode(start).has_value());
    }
    BOOST_TEST(encode(msg::ProcessStart{1, 1, "tbc", 255}).has_value());
    msg::ProcessStatus three_keys;
    three_keys.keys.resize(3); // at most two identities per process
    BOOST_TEST(!encode(three_keys).has_value());
}

// A log level order: a level of the log (0 names the configured one), at most 7 days, or
// the reserved value that leaves the time to the process.
BOOST_AUTO_TEST_CASE(a_log_level_order_is_bounded)
{
    static_assert(Request<msg::LogLevelSet> && Request<msg::LogLevelQuery>);
    static_assert(priority_of<msg::LogLevelSet>() == Priority::p0); // a command: it passes a busy link
    BOOST_TEST(to_string(msg::LogLevelSet::opcode) == "LogLevelSet");
    BOOST_TEST(to_string(msg::LogLevelQuery::opcode) == "LogLevelQuery");
    BOOST_TEST(raw(msg::LogLevelSet::opcode) == 0x0106u);
    BOOST_TEST(raw(msg::LogLevelQuery::opcode) == 0x0107u);

    // Its bytes: level (u8), seconds (u32 little-endian); the reply: configured, effective (u8), ordered (bool),
    // remaining seconds (u32).
    auto const set = encode(msg::LogLevelSet{LogLevel::debug, 600});
    BOOST_REQUIRE(set.has_value());
    BOOST_TEST((*set == std::vector<std::uint8_t>{6, 0x58, 0x02, 0, 0}));
    auto const state = encode(msg::LogLevelState{LogLevel::info, LogLevel::debug, true, 599});
    BOOST_REQUIRE(state.has_value());
    BOOST_TEST((*state == std::vector<std::uint8_t>{3, 6, 1, 0x57, 0x02, 0, 0}));
    auto const query = encode(msg::LogLevelQuery{});
    BOOST_REQUIRE(query.has_value());
    BOOST_TEST(query->empty());

    BOOST_TEST(encode(msg::LogLevelSet{LogLevel::configured, 0}).has_value());
    BOOST_TEST(encode(msg::LogLevelSet{LogLevel::debug, max_log_order_s}).has_value());
    BOOST_TEST(!encode(msg::LogLevelSet{LogLevel::debug, max_log_order_s + 1}).has_value());
    BOOST_TEST(!encode(msg::LogLevelSet{LogLevel::debug, log_order_default - 1}).has_value());
    // No time said: the reserved value, the process decides.
    BOOST_TEST(msg::LogLevelSet{}.seconds == log_order_default);
    auto const standard = encode(msg::LogLevelSet{LogLevel::debug, log_order_default});
    BOOST_REQUIRE(standard.has_value());
    BOOST_TEST((*standard == std::vector<std::uint8_t>{6, 0xFF, 0xFF, 0xFF, 0xFF}));
    for (std::uint32_t const bad : {max_log_order_s + 1, 0x7FFFFFFFu, 0xFFFFFFFEu})
    {
        cm::bytes::Writer w;
        w.u8(4);
        w.u32(bad);
        auto const decoded = decode<msg::LogLevelSet>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    BOOST_TEST(!encode(msg::LogLevelSet{static_cast<LogLevel>(7), 0}).has_value());
    for (std::uint8_t const level : {std::uint8_t{7}, std::uint8_t{255}})
    {
        auto const decoded = decode<msg::LogLevelSet>(std::vector<std::uint8_t>{level, 0, 0, 0, 0});
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    // A state names real levels: 1 to 6.
    BOOST_TEST(!encode(msg::LogLevelState{LogLevel::configured, LogLevel::info, false, 0}).has_value());
    BOOST_TEST(!decode<msg::LogLevelState>(std::vector<std::uint8_t>{3, 0, 0, 0, 0, 0, 0}).has_value());
    for (auto const* const name : {"configured", "error", "warning", "info", "basic", "detail", "debug"})
        BOOST_TEST(to_string(parse_log_level(name).value()) == name);
    BOOST_TEST(!parse_log_level("off").has_value());
}

// Following a process's lines: LogFollow is a request at P0 answered by the level's state; LogLines a
// stream (lost and counted, never replayed), bounded in lines, in each line's text and in its text all together.
BOOST_AUTO_TEST_CASE(following_a_process_is_bounded)
{
    static_assert(Request<msg::LogFollow> && Notification<msg::LogLines>);
    static_assert(std::is_same_v<msg::LogFollow::Reply, msg::LogLevelState>);
    static_assert(priority_of<msg::LogFollow>() == Priority::p0);
    static_assert(msg::LogLines::message_class == MessageClass::stream);
    static_assert(priority_of<msg::LogLines>() == Priority::p2);
    BOOST_TEST(to_string(msg::LogFollow::opcode) == "LogFollow");
    BOOST_TEST(to_string(msg::LogLines::opcode) == "LogLines");
    BOOST_TEST(raw(msg::LogFollow::opcode) == 0x0108u);
    BOOST_TEST(raw(msg::LogLines::opcode) == 0x0109u);

    // Its bytes: follow (bool), level (u8); a line: time (i64 ms), level (u8), text (u16 length, bytes).
    auto const follow = encode(msg::LogFollow{true, LogLevel::debug});
    BOOST_REQUIRE(follow.has_value());
    BOOST_TEST((*follow == std::vector<std::uint8_t>{1, 6}));
    BOOST_TEST(!encode(msg::LogFollow{true, LogLevel::configured}).has_value()); // a real level: 1-6
    BOOST_TEST(!encode(msg::LogFollow{true, static_cast<LogLevel>(7)}).has_value());
    BOOST_TEST(!decode<msg::LogFollow>(std::vector<std::uint8_t>{1, 0}).has_value());
    BOOST_TEST(!decode<msg::LogFollow>(std::vector<std::uint8_t>{0, 7}).has_value());
    BOOST_TEST(decode<msg::LogFollow>(std::vector<std::uint8_t>{0, 3}).has_value()); // stop

    msg::LogLines batch;
    batch.lost = 3;
    batch.lines.push_back(msg::LogLine{0x0102030405060708, LogLevel::warning, "hi"});
    auto const encoded = encode(batch);
    BOOST_REQUIRE(encoded.has_value());
    BOOST_TEST((*encoded == std::vector<std::uint8_t>{3, 0, 0, 0, 1, 0, 8, 7, 6, 5, 4, 3, 2, 1, 2, 2, 0, 'h', 'i'}));
    auto const decoded = decode<msg::LogLines>(*encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_TEST((*decoded == batch));

    // A line's level is a real one; its text at most limits::log_line bytes.
    batch.lines.front().level = LogLevel::configured;
    BOOST_TEST(!encode(batch).has_value());
    batch.lines.front().level = LogLevel::info;
    batch.lines.front().text.assign(limits::log_line, 'x');
    BOOST_TEST(encode(batch).has_value());
    batch.lines.front().text.push_back('x');
    BOOST_TEST(!encode(batch).has_value());

    // At most limits::log_lines lines, and limits::log_batch bytes of text all together.
    msg::LogLines many;
    many.lines.assign(limits::log_lines, msg::LogLine{1, LogLevel::debug, "x"});
    BOOST_TEST(encode(many).has_value());
    many.lines.push_back(msg::LogLine{1, LogLevel::debug, "x"});
    BOOST_TEST(!encode(many).has_value());
    msg::LogLines heavy;
    heavy.lines.assign(limits::log_batch / limits::log_line, msg::LogLine{1, LogLevel::info, std::string(limits::log_line, 'y')});
    BOOST_TEST(log_text_size(heavy.lines) == limits::log_batch);
    auto const full = encode(heavy);
    BOOST_REQUIRE(full.has_value());
    heavy.lines.push_back(msg::LogLine{1, LogLevel::info, "y"});
    BOOST_TEST(!encode(heavy).has_value());
    // The same bound when decoding: the bytes of a batch one byte over it are refused.
    heavy.lines.pop_back();
    auto over = *full;
    over[4] = static_cast<std::uint8_t>(heavy.lines.size() + 1); // one more line, of one byte
    for (std::uint8_t const byte : {std::uint8_t{1}, std::uint8_t{0}, std::uint8_t{0}, std::uint8_t{0}, std::uint8_t{0},
                                    std::uint8_t{0}, std::uint8_t{0}, std::uint8_t{0}, std::uint8_t{3}, std::uint8_t{1},
                                    std::uint8_t{0}, std::uint8_t{'y'}})
        over.push_back(byte);
    auto const refused = decode<msg::LogLines>(over);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error() == CodecError::invalid_value));
}

// Unsigned integers with both bounds, at every width: the bounds themselves pass; one below the minimum or above the
// maximum is refused by the encoder and by the decoder alike, always as invalid_value (never as truncated).
namespace
{
struct Bounded
{
    std::uint8_t a = 1;   // 1 .. 12
    std::uint16_t b = 10; // 10 .. 1000
    std::uint32_t c = 5;  // 5 .. 70000
    std::uint64_t d = 2;  // 2 .. 2^40
    std::uint8_t e = 0;   // 0 .. 3 (the maximum alone)

    static void fields(auto& self, auto& io)
    {
        io.u8(self.a, 1, 12);
        io.u16(self.b, 10, 1000);
        io.u32(self.c, 5, 70000);
        io.u64(self.d, 2, std::uint64_t{1} << 40);
        io.u8(self.e, 3);
    }
    friend bool operator==(Bounded const&, Bounded const&) = default;
};
} // namespace

BOOST_AUTO_TEST_CASE(integers_with_both_bounds)
{
    Bounded const low{1, 10, 5, 2, 0};
    Bounded const high{12, 1000, 70000, std::uint64_t{1} << 40, 3};
    for (auto const& value : {low, high})
    {
        auto const bytes = encode(value);
        BOOST_REQUIRE(bytes.has_value());
        BOOST_TEST(bytes->size() == 1U + 2U + 4U + 8U + 1U);
        BOOST_TEST(encoded_size(value) == bytes->size());
        auto const back = decode<Bounded>(*bytes);
        BOOST_REQUIRE(back.has_value());
        BOOST_TEST((*back == value));
    }
    // Each field out of its range, one at a time, below then above.
    auto const spoiled = [&](auto&& spoil) {
        Bounded value = low;
        spoil(value);
        auto const encoded = encode(value);
        BOOST_TEST((!encoded.has_value() && encoded.error() == CodecError::invalid_value));
        // The same bytes written raw: the decoder refuses them too.
        cm::bytes::Writer w;
        w.u8(value.a);
        w.u16(value.b);
        w.u32(value.c);
        w.u64(value.d);
        w.u8(value.e);
        auto const decoded = decode<Bounded>(w.view());
        BOOST_TEST((!decoded.has_value() && decoded.error() == CodecError::invalid_value));
    };
    spoiled([](Bounded& v) { v.a = 0; });
    spoiled([](Bounded& v) { v.a = 13; });
    spoiled([](Bounded& v) { v.b = 9; });
    spoiled([](Bounded& v) { v.b = 1001; });
    spoiled([](Bounded& v) { v.c = 4; });
    spoiled([](Bounded& v) { v.c = 70001; });
    spoiled([](Bounded& v) { v.d = 1; });
    spoiled([](Bounded& v) { v.d = (std::uint64_t{1} << 40) + 1; });
    spoiled([](Bounded& v) { v.e = 4; });
    // The first byte out of range, and the payload cut right after it: invalid_value, not truncated.
    std::array<std::uint8_t, 1> const zero{0};
    auto const cut = decode<Bounded>(zero);
    BOOST_TEST((!cut.has_value() && cut.error() == CodecError::invalid_value));
}

// A list cut to a budget (fit_list): items go from the end until the message fits, as many as fit.
BOOST_AUTO_TEST_CASE(lists_fit_in_a_budget)
{
    constexpr std::size_t budget = 64 * 1024;
    msg::PeerRegistry registry;
    msg::RegistryPeer peer;
    peer.name = std::string(limits::name, 'n');
    registry.peers.assign(10'000, peer);
    BOOST_TEST(encoded_size(registry) > budget);
    BOOST_TEST(fit_list(registry, registry.peers, budget));
    auto const encoded = encode(registry);
    BOOST_REQUIRE(encoded.has_value());
    BOOST_TEST(encoded->size() <= budget);
    BOOST_TEST(encoded->size() + encoded_size(peer) > budget); // as many as fit
    msg::PeerRegistry few;
    few.peers.assign(3, peer);
    BOOST_TEST(!fit_list(few, few.peers, budget));
    BOOST_TEST(few.peers.size() == 3u);
}

namespace
{

// The field types of protocol 3: i64, blob32, list32.
struct Wide
{
    std::int64_t value = 0;
    std::vector<std::uint8_t> block;
    std::vector<std::uint32_t> ids;

    static void fields(auto& self, auto& io)
    {
        io.i64(self.value);
        io.blob32(self.block, 100'000);
        io.list32(self.ids, 70'000);
    }
    bool operator==(const Wide&) const = default;
};

} // namespace

BOOST_AUTO_TEST_CASE(wide_fields)
{
    Wide wide;
    wide.value = -0x0102030405060708ll;
    wide.block.assign(70'000, 0xAB); // above a u16 length
    wide.ids.assign(66'000, 7);       // above a u16 count
    auto const bytes = encode(wide);
    BOOST_REQUIRE(bytes.has_value());
    BOOST_TEST(bytes->size() == 8 + 4 + 70'000 + 4 + 66'000 * 4);
    BOOST_TEST(encoded_size(wide) == bytes->size());
    auto const back = decode<Wide>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == wide));
    BOOST_TEST((*bytes)[0] == 0xF8); // little-endian two's complement

    auto too_long = wide;
    too_long.block.assign(100'001, 0);
    BOOST_TEST((encode(too_long).error() == CodecError::too_long));
    too_long = wide;
    too_long.ids.assign(70'001, 0);
    BOOST_TEST((encode(too_long).error() == CodecError::too_long));

    // A length above the bound is refused before reading the bytes; a length beyond the payload is truncated.
    cm::bytes::Writer w;
    w.u64(0);
    w.u32(100'001);
    BOOST_TEST((decode<Wide>(w.view()).error() == CodecError::too_long));
    cm::bytes::Writer short_block;
    short_block.u64(0);
    short_block.u32(10);
    short_block.u8(1);
    BOOST_TEST((decode<Wide>(short_block.view()).error() == CodecError::truncated));
    cm::bytes::Writer many;
    many.u64(0);
    many.u32(0);
    many.u32(70'001);
    BOOST_TEST((decode<Wide>(many.view()).error() == CodecError::too_long));
}

BOOST_AUTO_TEST_CASE(lists_above_their_limit)
{
    msg::Capabilities capabilities;
    capabilities.maps.assign(limits::maps + 1, 0);
    BOOST_TEST(!encode(capabilities).has_value());

    cm::bytes::Writer w;
    w.u8(0);
    w.u8(0);
    w.u16(static_cast<std::uint16_t>(limits::maps + 1)); // count only: refused before reading the elements
    auto const decoded = decode<msg::Capabilities>(w.view());
    BOOST_REQUIRE(!decoded.has_value());
    BOOST_TEST((decoded.error() == CodecError::too_long));
}

BOOST_AUTO_TEST_CASE(invalid_values)
{
    {
        cm::bytes::Writer w;
        w.u8(5); // GoodbyeReason has 0..4
        w.string_u16("");
        auto const decoded = decode<msg::Goodbye>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    {
        cm::bytes::Writer w;
        w.u8(2); // a bool is 0 or 1
        w.u8(0);
        w.u16(0);
        auto const decoded = decode<msg::Capabilities>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    {
        msg::Goodbye goodbye{static_cast<GoodbyeReason>(9), ""};
        auto const encoded = encode(goodbye);
        BOOST_REQUIRE(!encoded.has_value());
        BOOST_TEST((encoded.error() == CodecError::invalid_value));
    }
}

// Closed like every enumeration: one protocol version on both sides, so a code above the last is an error.
BOOST_AUTO_TEST_CASE(error_codes_are_closed)
{
    for (std::uint16_t const code : {std::uint16_t{0x000A}, std::uint16_t{0x0100}, std::uint16_t{0x7777}})
    {
        cm::bytes::Writer w;
        w.u16(code);
        w.string_u16("from elsewhere");
        w.u32(0);
        auto const decoded = decode<msg::Error>(w.view());
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::invalid_value));
    }
    BOOST_TEST(!encode(msg::Error{Errc::timeout, "local"}).has_value()); // local codes never travel...
    BOOST_TEST((wire_code(Errc::timeout) == Errc::internal));          // ... they are sent as `internal`
    BOOST_TEST((wire_code(Errc::refused) == Errc::refused));
}

BOOST_AUTO_TEST_CASE(frame_then_payload)
{
    auto const status = sample<msg::ProcessStatus>();
    auto const bytes = make_frame(raw(msg::ProcessStatus::opcode), 0, 0, status);
    BOOST_REQUIRE(bytes.has_value());
    FrameDecoder decoder;
    decoder.feed(*bytes);
    auto frame = decoder.next();
    BOOST_REQUIRE(frame.has_value() && frame->has_value());
    BOOST_TEST((*frame)->opcode == raw(msg::ProcessStatus::opcode));
    auto const decoded = decode<msg::ProcessStatus>((*frame)->payload);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_TEST((*decoded == status));
}

BOOST_AUTO_TEST_CASE(message_kinds)
{
    static_assert(Request<msg::Hello> && Request<msg::NodeHello>);
    static_assert(Notification<msg::ProcessStart> && Notification<msg::ProcessStop>); // commands: CommandAck
    static_assert(Notification<msg::Heartbeat> && Notification<msg::Goodbye> && Notification<msg::Error>);
    static_assert(Notification<msg::ProcessStatus>);
    static_assert(Request<msg::SessionTable> && Request<msg::LeaseReserve> && Request<msg::HolderOf>);
    static_assert(Notification<msg::PeerRegistry> && Notification<msg::ProcessDead>);
    static_assert(Notification<msg::CharacterCounts>);
    static_assert(std::is_same_v<msg::HolderOf::Reply, msg::Holder>);
    static_assert(!Request<msg::Welcome> && !Notification<msg::Welcome>); // a reply
    static_assert(std::is_same_v<msg::Hello::Reply, msg::Welcome>);
    static_assert(Notification<msg::DurableAck> && Notification<msg::WriteRefused> && Notification<msg::CommandAck>);
    static_assert(!Message<msg::DurableAckEntry> && !Message<msg::Greeting>); // records
    static_assert(!Classified<Wide>);
    BOOST_TEST(to_string(msg::NodeHello::opcode) == "NodeHello");
    BOOST_TEST(to_string(msg::LeaseReserve::opcode) == "LeaseReserve");
    BOOST_TEST(to_string(Errc::refused) == "refused");
    BOOST_TEST(is_wire_code(Errc::refused));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(version)

// The start of Hello and Welcome (version, software) is frozen: a peer of any version reads it, so a mismatch is
// refused with both versions and both programs named.
BOOST_AUTO_TEST_CASE(hello_and_welcome_start_with_the_greeting)
{
    auto const hello = sample<msg::Hello>();
    auto const greeting = decode_prefix<msg::Greeting>(*encode(hello));
    BOOST_REQUIRE(greeting.has_value());
    BOOST_TEST(greeting->version == protocol_version);
    BOOST_TEST(greeting->software == hello.software);

    auto const welcome = sample<msg::Welcome>();
    auto const from_welcome = decode_prefix<msg::Greeting>(*encode(welcome));
    BOOST_REQUIRE(from_welcome.has_value());
    BOOST_TEST(from_welcome->version == protocol_version);
    BOOST_TEST(from_welcome->software == welcome.software);

    // A protocol 1 Hello (version range [1, 1], no feature, "the node"): its first u16 still reads as 1.
    cm::bytes::Writer old;
    old.u16(1);
    old.u16(1);
    old.u16(0);
    old.string_u16("cm_node");
    BOOST_TEST(old.view()[0] == 1);
    BOOST_TEST(old.view()[1] == 0);
}

// The name of any character: a batch of 1 to 256 character GUIDs, one answer per GUID.
BOOST_AUTO_TEST_CASE(a_name_query_is_bounded)
{
    static_assert(Request<msg::NameQuery> && std::is_same_v<msg::NameQuery::Reply, msg::NameList>);
    static_assert(msg::NameQuery::message_class == MessageClass::read);
    BOOST_TEST(raw(msg::NameQuery::opcode) == 0x1650u);
    BOOST_TEST(to_string(msg::NameQuery::opcode) == "NameQuery");

    msg::NameQuery query;
    BOOST_TEST(!encode(query).has_value()); // at least one
    query.characters.assign(msg::max_name_query, limits::max_character);
    BOOST_TEST(encode(query).has_value());
    query.characters.push_back(1);
    BOOST_TEST(!encode(query).has_value());
    BOOST_TEST(!encode(msg::NameQuery{{1, 0}}).has_value());           // not a character's GUID
    BOOST_TEST(!encode(msg::NameQuery{{0x80000000u}}).has_value());

    // An answer: known with its name, or unknown with nothing.
    msg::NameList list;
    list.names.push_back({7, msg::NameState::known, "Maria", {}, 1, 1, 1});
    list.names.push_back({8, msg::NameState::unknown, {}, {}, 0, 0, 0});
    auto const bytes = encode(list);
    BOOST_REQUIRE(bytes.has_value());
    auto const back = decode<msg::NameList>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == list));
    list.names.assign(msg::max_name_query + 1, msg::CharacterName{});
    BOOST_TEST(!encode(list).has_value());
}

// The channels' game data: a map's, at every connection, before SocialHello; every list and text bounded.
BOOST_AUTO_TEST_CASE(the_game_data_of_the_channels_is_bounded)
{
    static_assert(Notification<msg::SocialGameData>);
    static_assert(msg::SocialGameData::message_class == MessageClass::state);
    BOOST_TEST(raw(msg::SocialGameData::opcode) == 0x2105u);
    BOOST_TEST(to_string(msg::SocialGameData::opcode) == "SocialGameData");
    // Before SocialHello on the same link: the same priority, so never overtaken by it.
    BOOST_TEST((priority_of<msg::SocialGameData>() == priority_of<msg::SocialHello>()));

    msg::SocialGameData data;
    data.expansion = Expansion::tbc;
    data.source = "2.4.3.8606 enUS";
    data.city = 3459;
    data.channels.push_back({1, 0x3, {"General - %s", "General", "G\xC3\xA9n\xC3\xA9ral - %s"}});
    data.channels.push_back({2, 0x3B, {"Trade - %s", "Trade"}});
    data.capitals = {1519, 1637};
    data.city_zones = {1519, 1637, 3703};
    auto const bytes = encode(data);
    BOOST_REQUIRE(bytes.has_value());
    auto const back = decode<msg::SocialGameData>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == data));

    // The largest of each bound goes; one more does not.
    auto largest = data;
    largest.source.assign(msg::max_game_data_source, 's');
    std::vector<std::string> const names(msg::max_game_channel_names, std::string(msg::max_game_channel_name, 'n'));
    largest.channels.assign(msg::max_game_channels, msg::GameChannelRule{0xFFFFFFFFU, 0xFFFFFFFFU, names});
    largest.capitals.assign(msg::max_game_capitals, 1);
    largest.city_zones.assign(msg::max_game_city_zones, 1);
    auto const big = encode(largest);
    BOOST_REQUIRE(big.has_value());
    BOOST_TEST((decode<msg::SocialGameData>(*big) == largest));
    auto const fails = [&](auto change) {
        auto wrong = largest;
        change(wrong);
        return !encode(wrong).has_value();
    };
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.source.push_back('s'); }));
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.channels.push_back(d.channels.front()); }));
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.channels.front().names.emplace_back("x"); }));
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.channels.front().names.front().push_back('n'); }));
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.channels.front().number = 0; })); // 0 names a custom channel
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.capitals.push_back(1); }));
    BOOST_TEST(fails([](msg::SocialGameData& d) { d.city_zones.push_back(1); }));

    // A reader never reads past its bounds: an expansion out of range, a truncated or a padded payload.
    auto wrong = *bytes;
    wrong[1] = 3; // after its realm: past wotlk
    BOOST_TEST(!decode<msg::SocialGameData>(wrong).has_value());
    auto truncated = *bytes;
    truncated.pop_back();
    BOOST_TEST(!decode<msg::SocialGameData>(truncated).has_value());
    auto padded = *bytes;
    padded.push_back(0);
    BOOST_TEST(!decode<msg::SocialGameData>(padded).has_value());
}

// Groups and guilds, between the social service and the store: the largest of each goes, nothing beyond.
BOOST_AUTO_TEST_CASE(the_groups_and_the_guilds_are_bounded)
{
    static_assert(Request<msg::MirrorLoad> && Request<msg::GroupEdit> && Request<msg::GuildEdit> && Request<msg::GuildLogQuery>);
    static_assert(Notification<msg::GroupChanged> && Notification<msg::GuildChanged>);
    static_assert(msg::GroupEdit::message_class == MessageClass::durable_keyed && msg::GuildEdit::message_class == MessageClass::durable_keyed);
    // The changes come before the reply of the edit that made them, and after the answer that did not know them: one priority for all.
    static_assert(priority_of<msg::GroupChanged>() == priority_of<msg::GroupEdit>() && priority_of<msg::GuildChanged>() == priority_of<msg::GuildEdit>());
    static_assert(priority_of<msg::MirrorLoad>() == priority_of<msg::GroupEdit>() && priority_of<msg::MirrorLoad>() == priority_of<msg::GuildEdit>());

    auto const refused = []<class T>(T wrong, auto change) {
        BOOST_TEST(encode(wrong).has_value());
        change(wrong);
        return !encode(wrong).has_value();
    };
    msg::GroupEdit edit;
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.key = 0; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.realm = 0; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.op = static_cast<msg::GroupOp>(13); }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.actor = limits::max_character + 1; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.subgroup = msg::subgroup_count; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.flags = msg::group_member::all + 1; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.dungeon_difficulty = msg::max_dungeon_difficulty + 1; }));
    BOOST_TEST(refused(edit, [](msg::GroupEdit& e) { e.raid_difficulty = msg::max_raid_difficulty + 1; }));
    msg::GuildEdit guild;
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.key = 0; }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.guild = 0; }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.version = 0; }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.actor = 0; }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.op = static_cast<msg::GuildOp>(15); }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.rights = msg::guild_right::all + 1; }));
    BOOST_TEST(refused(guild, [](msg::GuildEdit& e) { e.text.assign(msg::max_guild_text_bytes + 1, 't'); }));

    // Every change has a name and travels; the next value does not.
    for (std::uint8_t i = 0; i <= static_cast<std::uint8_t>(msg::GroupChange::renamed); ++i)
        BOOST_TEST(to_string(static_cast<msg::GroupChange>(i)) != "?");
    for (std::uint8_t i = 0; i <= static_cast<std::uint8_t>(msg::GuildChange::renamed); ++i)
        BOOST_TEST(to_string(static_cast<msg::GuildChange>(i)) != "?");
    BOOST_TEST(refused(msg::GroupChanged{.change = msg::GroupChange::renamed, .character = 7, .name = "Maria"},
        [](msg::GroupChanged& c) { c.change = static_cast<msg::GroupChange>(9); }));
    BOOST_TEST(refused(msg::GuildChanged{.change = msg::GuildChange::renamed, .character = 7, .text = "Maria"},
        [](msg::GuildChanged& c) { c.change = static_cast<msg::GuildChange>(13); }));

    // What one MirrorLoad may ask fits in one message, however large each guild is.
    msg::GuildMirror largest;
    largest.ranks.assign(msg::max_guild_rank_count, msg::GuildRank{.name = std::string(msg::max_rank_name_bytes, 'r')});
    largest.members.assign(msg::max_guild_members, msg::GuildMember{.public_note = std::string(msg::max_guild_note_bytes, 'p'),
        .officer_note = std::string(msg::max_guild_note_bytes, 'o'), .name = std::string(msg::max_name_bytes, 'n')});
    largest.name.assign(msg::max_guild_name_bytes, 'g');
    largest.motd.assign(msg::max_guild_motd_bytes, 'm');
    largest.info.assign(msg::max_guild_info_bytes, 'i');
    msg::MirrorLoaded loaded;
    loaded.guilds.assign(msg::mirror_load_guilds, largest);
    auto const bytes = encode(loaded);
    BOOST_REQUIRE(bytes.has_value());
    auto const back = decode<msg::MirrorLoaded>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == loaded));
    loaded = {};
    loaded.groups.assign(msg::mirror_load_groups,
        msg::GroupMirror{.members = std::vector<msg::GroupMember>(msg::raid_size, msg::GroupMember{.name = std::string(msg::max_name_bytes, 'n')})});
    BOOST_TEST(encode(loaded).has_value());
    largest.members.push_back(largest.members.front());
    BOOST_TEST(!encode(largest).has_value());
}

BOOST_AUTO_TEST_CASE(the_group_of_a_player)
{
    msg::PlayerGroup const its{.realm = 2, .character = 7, .group = 21, .subgroup = 7, .leads = true};
    auto const bytes = encode(its);
    BOOST_REQUIRE(bytes.has_value());
    BOOST_TEST(bytes->size() == 11U);
    auto const back = decode<msg::PlayerGroup>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == its));
    BOOST_TEST(!encode(msg::PlayerGroup{.character = 7, .group = 21, .subgroup = 8}).has_value()); // a raid has eight
}

// What the social service says is for a character, not for whoever has its session.
BOOST_AUTO_TEST_CASE(an_event_names_its_characters)
{
    msg::ChatEvent line;
    line.to = {{.session = 7, .character = 11}, {.session = 9, .character = 12}};
    line.text = "hello";
    auto const bytes = encode(line);
    BOOST_REQUIRE(bytes.has_value());
    BOOST_TEST(bytes->size() == encoded_size(line));
    auto const back = decode<msg::ChatEvent>(*bytes);
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((*back == line));
    line.to[1].character = 0;
    BOOST_TEST(!encode(line).has_value());
    line.to[1] = {.session = 0, .character = 12};
    BOOST_TEST(!encode(line).has_value());
}

BOOST_AUTO_TEST_CASE(one_version)
{
    BOOST_TEST(protocol_version == 29);
    BOOST_TEST(msg::Hello{}.version == protocol_version);
    BOOST_TEST(msg::Welcome{}.version == protocol_version);
}

BOOST_AUTO_TEST_SUITE_END()
