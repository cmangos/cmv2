// SPDX-License-Identifier: MIT
#include "cli/Terminal.h"

#include <cm/log/Log.h>

#ifdef _WIN32
#include <algorithm>

#include <io.h>
#include <windows.h>
#endif

namespace cm::cli
{

namespace
{

#ifdef _WIN32
std::wstring to_wide(std::string_view text)
{
    auto const size = static_cast<int>(text.size());
    std::wstring out(static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()));
    return out;
}
#endif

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

#ifdef _WIN32
bool put(std::FILE* out, std::string_view text)
{
    if (text.empty())
        return true;
    auto* const console = reinterpret_cast<HANDLE>(::_get_osfhandle(::_fileno(out)));
    DWORD mode = 0;
    if (::GetConsoleMode(console, &mode) == 0)
        return std::fwrite(text.data(), 1, text.size(), out) == text.size() && std::fflush(out) == 0;
    auto const wide = to_wide(text);
    for (std::size_t at = 0; at < wide.size();)
    {
        DWORD done = 0;
        auto const size = static_cast<DWORD>(std::min<std::size_t>(wide.size() - at, 8192));
        if (::WriteConsoleW(console, wide.data() + at, size, &done, nullptr) == 0 || done == 0)
            return false;
        at += done;
    }
    return true;
}
#else
bool put(std::FILE* out, std::string_view text)
{
    return std::fwrite(text.data(), 1, text.size(), out) == text.size() && std::fflush(out) == 0;
}
#endif

cm::expected<void, std::string> read_yes(std::string_view question)
{
    if (!cm::log::input_is_typed())
        return cm::unexpected(std::string{"this cannot be undone: add --yes to do it without being asked"});
    put(stderr, question); // seen even when the answer goes to a file
    std::string line;
    for (int c = std::fgetc(stdin); c != '\n' && c != EOF; c = std::fgetc(stdin))
        if (c != '\r' && line.size() < 16)
            line.push_back(static_cast<char>(c));
    if (line != "yes")
        return cm::unexpected(std::string{"nothing was done"});
    return {};
}

cm::expected<std::string, std::string> read_password(std::string_view prompt, bool confirm)
{
    if (!cm::log::input_is_typed())
        return piped();
    auto const none = [] { return cm::unexpected(std::string{"no password typed"}); };
    auto first = cm::log::read_secret(prompt);
    if (!first)
        return none();
    if (confirm)
    {
        auto const second = cm::log::read_secret("again: ");
        if (!second)
            return none();
        if (*first != *second)
            return cm::unexpected(std::string{"the two passwords differ"});
    }
    return std::move(*first);
}

} // namespace cm::cli
