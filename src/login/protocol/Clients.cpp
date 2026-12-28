// SPDX-License-Identifier: MIT
#include "login/protocol/Clients.h"

#include "login/protocol/Builds.h"

#include <utility>

namespace cm::login
{

namespace
{

// Calls `word` for each word of `text`, in lower case.
template <class F>
void each_word(std::string_view text, F&& word)
{
    std::string one;
    for (auto const c : text)
    {
        if (c != ' ' && c != ',')
            one.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
        else if (!one.empty())
            word(std::exchange(one, {}));
    }
    if (!one.empty())
        word(one);
}

} // namespace

bool AllowedClients::allows_build(std::uint16_t build) const noexcept
{
    if (any())
        return true;
    auto const info = find_accepted_build(build);
    if (!info)
        return false;
    return allows(info->major == 1 ? link::Expansion::classic : info->major == 2 ? link::Expansion::tbc : link::Expansion::wotlk);
}

std::string AllowedClients::text() const
{
    std::string out;
    for (std::size_t i = 0; i < link::expansion_count; ++i)
        if (auto const client = static_cast<link::Expansion>(i); (m_set & bit(client)) != 0)
            out += (out.empty() ? "" : " ") + std::string{link::to_string(client)};
    return out;
}

std::optional<AllowedClients> AllowedClients::parse(std::string_view words)
{
    AllowedClients out;
    bool wrong = false;
    int count = 0;
    bool every = false;
    each_word(words, [&](std::string_view word) {
        ++count;
        if (word == "any")
            every = true;
        else if (auto const client = link::parse_expansion(word))
            out.m_set |= bit(*client);
        else
            wrong = true;
    });
    if (wrong || count == 0 || (every && count != 1))
        return std::nullopt;
    return out;
}

AllowedClients AllowedClients::stored(std::string_view text)
{
    AllowedClients out;
    each_word(text, [&](std::string_view word) {
        auto const client = link::parse_expansion(word);
        out.m_set |= client ? bit(*client) : unknown;
    });
    return out;
}

} // namespace cm::login
