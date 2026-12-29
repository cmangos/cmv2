// SPDX-License-Identifier: MIT
// What the commands write, and the passwords they read.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdio>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace cm::cli
{

// UTF-8 text to stdout or stderr, at once; as it should look in a Windows console too. False when nobody reads it any more.
bool put(std::FILE* out, std::string_view text);

// One line.
template <class... Args>
void say(std::FILE* out, std::format_string<Args...> format, Args&&... args)
{
    put(out, std::format(format, std::forward<Args>(args)...) + "\n");
}

inline constexpr std::size_t max_password_line = 1024; // far above any password a client can type

// A password: asked in the terminal, without showing it (twice when `confirm`); else one line of stdin.
[[nodiscard]] cm::expected<std::string, std::string> read_password(std::string_view prompt, bool confirm);

// Asks for a "yes" in the terminal, written in full. An error when nobody types: a script says so with its arguments.
[[nodiscard]] cm::expected<void, std::string> read_yes(std::string_view question);

} // namespace cm::cli
