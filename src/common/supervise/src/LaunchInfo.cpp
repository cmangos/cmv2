// SPDX-License-Identifier: MIT
#include <cm/supervise/LaunchInfo.h>
#include <cm/supervise/Profiles.h>

#include <array>
#include <charconv>
#include <limits>
#include <system_error>

namespace cm::supervise
{

namespace
{

// A decimal number without sign, without leading zero, within [1, max].
template <class T>
std::optional<T> parse_number(std::string_view text, T max)
{
    if (text.empty() || text.size() > 20 || (text.size() > 1 && text.front() == '0'))
        return std::nullopt;
    std::uint64_t value = 0;
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value == 0 || value > max)
        return std::nullopt;
    return static_cast<T>(value);
}

bool is_word(std::string_view text) noexcept
{
    if (text.empty())
        return false;
    for (char const c : text)
        if (c <= ' ' || c > '~')
            return false;
    return true;
}

// Printable ASCII words separated by one space: no leading, trailing or double space.
bool is_valid_value_text(std::string_view value) noexcept
{
    if (value.empty() || value.front() == ' ' || value.back() == ' ')
        return false;
    char previous = 'x';
    for (char const c : value)
    {
        if (c < ' ' || c > '~' || (c == ' ' && previous == ' '))
            return false;
        previous = c;
    }
    return true;
}

// Host names, IPv4 and IPv6 addresses: printable, no space, no '/', no brackets.
bool is_valid_host(std::string_view host) noexcept
{
    if (host.empty() || host.size() > link::limits::host)
        return false;
    for (char const c : host)
        if (c <= ' ' || c > '~' || c == '/' || c == '[' || c == ']')
            return false;
    return true;
}

enum Key : std::size_t
{
    key_process,
    key_realm,
    key_profile,
    key_identity,
    key_login,
    key_store,
    key_social,
    key_centre_key,
    key_count,
};

constexpr std::array<std::string_view, key_count> key_names{"process", "realm",  "profile", "identity",
                                                            "login",   "store",  "social",  "centre_key"};

std::optional<std::size_t> known_key(std::string_view key) noexcept
{
    for (std::size_t i = 0; i < key_count; ++i)
        if (key == key_names[i])
            return i;
    return std::nullopt;
}

// The rules both directions share, on a block already read: identities, realm.
std::optional<std::string> check_identities(const LaunchInfo& info)
{
    if (info.identities.empty())
        return "identity: missing";
    if (info.identities.size() > link::limits::identities)
        return "identity: at most two";
    bool game = false;
    bool centre = false;
    for (std::size_t i = 0; i < info.identities.size(); ++i)
    {
        auto const kind = info.identities[i].kind;
        bool const of_the_centre = !link::is_game_kind(kind) || (link::is_centre_kind(kind) && info.identities.size() == 1 && info.realm == 0);
        (of_the_centre ? centre : game) = true;
        for (std::size_t j = 0; j < i; ++j)
            if (info.identities[j].kind == kind)
                return "identity: " + std::string{link::to_string(kind)} + " given twice";
    }
    if (game && centre)
        return std::string{"identity: a game process and a centre service never share a process"};
    if (centre && info.identities.size() > 1)
        return std::string{"identity: a centre service has one identity"};
    if (game && (info.realm < link::limits::min_realm_id || info.realm > link::limits::max_realm_id))
        return std::string{"realm: a game process serves one realm (1 to 255)"};
    if (centre && info.realm != 0)
        return std::string{"realm: a centre service has none"};
    return std::nullopt;
}

} // namespace

bool is_block_value(std::string_view value) noexcept
{
    return is_valid_value_text(value);
}

std::string encode_text(std::string_view text)
{
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (char const c : text)
    {
        auto const byte = static_cast<unsigned char>(c);
        if (byte > ' ' && byte <= '~' && c != '%')
        {
            out += c;
            continue;
        }
        out += '%';
        out += digits[byte >> 4];
        out += digits[byte & 0x0F];
    }
    return out;
}

std::optional<std::string> decode_text(std::string_view value)
{
    auto const digit = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    };
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] != '%')
        {
            out += value[i];
            continue;
        }
        if (i + 2 >= value.size())
            return std::nullopt;
        auto const high = digit(value[i + 1]);
        auto const low = digit(value[i + 2]);
        if (high < 0 || low < 0)
            return std::nullopt;
        out += static_cast<char>((high << 4) | low);
        i += 2;
    }
    return out;
}

std::string to_string(const Address& address)
{
    if (address.host.find(':') != std::string::npos)
        return "[" + address.host + "]:" + std::to_string(address.port);
    return address.host + ":" + std::to_string(address.port);
}

std::optional<Address> parse_address(std::string_view text)
{
    std::string_view host;
    std::string_view port;
    if (text.starts_with('['))
    {
        auto const close = text.find(']');
        if (close == std::string_view::npos || close + 1 >= text.size() || text[close + 1] != ':')
            return std::nullopt;
        host = text.substr(1, close - 1);
        port = text.substr(close + 2);
        if (host.find(':') == std::string_view::npos)
            return std::nullopt; // brackets are for IPv6 only
    }
    else
    {
        auto const colon = text.rfind(':');
        if (colon == std::string_view::npos)
            return std::nullopt;
        host = text.substr(0, colon);
        port = text.substr(colon + 1);
        if (host.find(':') != std::string_view::npos)
            return std::nullopt; // IPv6 without brackets
    }
    if (!is_valid_host(host))
        return std::nullopt;
    auto const number = parse_number<std::uint16_t>(port, std::numeric_limits<std::uint16_t>::max());
    if (!number)
        return std::nullopt;
    return Address{std::string{host}, *number};
}

const LaunchIdentity* LaunchInfo::identity(link::ProcessKind kind) const noexcept
{
    for (auto const& entry : identities)
        if (entry.kind == kind)
            return &entry;
    return nullptr;
}

std::optional<std::string_view> LaunchInfo::extra_value(std::string_view key) const noexcept
{
    for (auto const& [name, value] : extra)
        if (name == key)
            return std::string_view{value};
    return std::nullopt;
}

cm::expected<std::string, std::string> LaunchInfo::to_string() const
{
    if (process_id == 0)
        return cm::unexpected(std::string{"process: the id must not be 0"});
    if (!is_valid_profile_name(profile))
        return cm::unexpected(std::string{"profile: invalid name"});
    if (auto const wrong = check_identities(*this))
        return cm::unexpected(*wrong);

    std::string text{launch_block_format};
    auto add = [&](std::string_view key, std::string_view value) {
        text += '\n';
        text += key;
        text += ' ';
        text += value;
    };
    add("process", std::to_string(process_id));
    if (realm != 0)
        add("realm", std::to_string(realm));
    add("profile", profile);
    for (auto const& entry : identities)
    {
        auto line = entry.invitation.to_string();
        if (!line)
            return cm::unexpected("identity: " + std::string{link::to_string(line.error())});
        add("identity", std::string{link::to_string(entry.kind)} + " " + *line);
    }
    for (auto const& [key, address] : {std::pair{"login", &login}, std::pair{"store", &store},
                                       std::pair{"social", &social}})
    {
        if (!is_valid_host(address->host) || address->port == 0)
            return cm::unexpected(std::string{key} + ": invalid address");
        add(key, cm::supervise::to_string(*address));
    }
    add("centre_key", centre_key.to_string());
    for (auto const& [key, value] : extra)
    {
        if (!is_word(key) || known_key(key) || !is_valid_value_text(value))
            return cm::unexpected("extra line \"" + key + "\": invalid");
        add(key, value);
    }
    text += '\n';
    if (text.size() > max_launch_block)
        return cm::unexpected(std::string{"too long"});
    return text;
}

cm::expected<LaunchInfo, std::string> LaunchInfo::parse(std::string_view text)
{
    using Result = cm::expected<LaunchInfo, std::string>;
    auto fail = [](std::string why) -> Result { return cm::unexpected(std::move(why)); };
    if (text.size() > max_launch_block)
        return fail("more than " + std::to_string(max_launch_block) + " bytes");

    LaunchInfo info;
    std::array<bool, key_count> seen{};
    bool first = true;
    std::size_t number = 0;
    while (!text.empty())
    {
        auto const end = text.find('\n');
        auto const line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++number;
        auto const where = "line " + std::to_string(number) + ": ";
        if (first)
        {
            if (line != launch_block_format)
                return fail(std::string{"not a launch block (expected \""} + std::string{launch_block_format} +
                            "\" on the first line)");
            first = false;
            continue;
        }
        if (line.empty() && text.empty())
            break; // the final newline
        auto const space = line.find(' ');
        if (space == std::string_view::npos || space == 0)
            return fail(where + "expected \"<key> <value>\"");
        auto const key = line.substr(0, space);
        auto const value = line.substr(space + 1);
        if (!is_word(key) || !is_valid_value_text(value))
            return fail(where + "invalid key or value");
        auto const index = known_key(key);
        if (!index)
        {
            info.extra.emplace_back(std::string{key}, std::string{value});
            continue;
        }
        if (seen[*index] && *index != key_identity)
            return fail(std::string{key} + ": given twice");
        seen[*index] = true;
        switch (*index)
        {
        case key_process: {
            auto const id = parse_number<std::uint64_t>(value, std::numeric_limits<std::uint64_t>::max());
            if (!id)
                return fail("process: not a valid id");
            info.process_id = *id;
            break;
        }
        case key_realm: {
            auto const realm = parse_number<std::uint32_t>(value, link::limits::max_realm_id);
            if (!realm)
                return fail("realm: not a valid id (1 to 255)");
            info.realm = *realm;
            break;
        }
        case key_profile:
            if (!is_valid_profile_name(value))
                return fail("profile: invalid name");
            info.profile = std::string{value};
            break;
        case key_identity: {
            auto const split = value.find(' ');
            if (split == std::string_view::npos)
                return fail("identity: expected \"<kind> <invitation>\"");
            auto const kind = link::parse_process_kind(value.substr(0, split));
            if (!kind)
                return fail("identity: unknown kind \"" + std::string{value.substr(0, split)} + "\"");
            auto invitation = link::Invitation::parse(value.substr(split + 1));
            if (!invitation)
                return fail("identity: " + std::string{link::to_string(invitation.error())});
            if (info.identities.size() >= link::limits::identities)
                return fail("identity: at most two");
            info.identities.push_back({*kind, std::move(*invitation)});
            break;
        }
        case key_login:
        case key_store:
        case key_social: {
            auto address = parse_address(value);
            if (!address)
                return fail(std::string{key} + ": not a valid address (host:port)");
            (*index == key_login ? info.login : *index == key_store ? info.store : info.social) = std::move(*address);
            break;
        }
        case key_centre_key: {
            auto const fingerprint = link::Fingerprint::parse(value);
            if (!fingerprint)
                return fail("centre_key: not a valid fingerprint");
            info.centre_key = *fingerprint;
            break;
        }
        default: break;
        }
    }
    if (first)
        return fail("empty");
    for (std::size_t i = 0; i < key_count; ++i)
        if (!seen[i] && i != key_realm)
            return fail(std::string{key_names[i]} + ": missing");
    if (auto const wrong = check_identities(info))
        return fail(*wrong);
    return info;
}

} // namespace cm::supervise
