// SPDX-License-Identifier: MIT
#include "cli/Terminal.h"

namespace cm::cli
{

namespace
{

cm::expected<std::string, std::string> typed(HiddenKeys& keys, std::string_view prompt)
{
    put(stderr, prompt);
    HiddenLine line;
    auto state = HiddenLine::State::typing;
    while (state == HiddenLine::State::typing)
    {
        auto const key = keys.next();
        if (!key)
            state = HiddenLine::State::given_up;
        for (std::size_t i = 0; key && i < key->size() && state == HiddenLine::State::typing; ++i)
            state = line.feed((*key)[i]);
    }
    put(stderr, "\n");
    if (state == HiddenLine::State::given_up)
        return cm::unexpected(std::string{"no password typed"});
    if (line.too_long())
        return cm::unexpected(std::string{"password too long"});
    return line.text();
}

// One line of stdin, which is not a terminal.
cm::expected<std::string, std::string> piped()
{
    std::string line;
    for (int c = std::fgetc(stdin); c != '\n'; c = std::fgetc(stdin))
    {
        if (c == EOF)
        {
            if (line.empty())
                return cm::unexpected(std::string{"no password on stdin (give it as one line)"});
            break;
        }
        if (line.size() == max_password_line)
            return cm::unexpected(std::string{"the line on stdin is too long for a password"});
        line.push_back(static_cast<char>(c));
    }
    if (line.ends_with('\r'))
        line.pop_back();
    return line;
}

} // namespace

HiddenLine::State HiddenLine::feed(char byte)
{
    switch (byte)
    {
    case '\r':
    case '\n':
        return State::done;
    case '\x03': // Ctrl-C
    case '\x04': // Ctrl-D
        return State::given_up;
    case '\x15': // Ctrl-U
        m_text.clear();
        m_too_long = false;
        return State::typing;
    case '\x08':
    case '\x7F':
        // A whole character: the bytes that continue it, then its first one.
        while (!m_text.empty() && (static_cast<unsigned char>(m_text.back()) & 0xC0U) == 0x80U)
            m_text.pop_back();
        if (!m_text.empty())
            m_text.pop_back();
        return State::typing;
    default:
        break;
    }
    if (static_cast<unsigned char>(byte) < 0x20)
        return State::typing;
    if (m_text.size() == max_password_line)
        m_too_long = true;
    else
        m_text.push_back(byte);
    return State::typing;
}

cm::expected<std::string, std::string> read_password(std::string_view prompt, bool confirm)
{
    auto const keys = HiddenKeys::open();
    if (!keys)
        return piped();
    auto first = typed(*keys, prompt);
    if (!first || !confirm)
        return first;
    auto const second = typed(*keys, "again: ");
    if (!second)
        return second;
    if (*first != *second)
        return cm::unexpected(std::string{"the two passwords differ"});
    return first;
}

} // namespace cm::cli
