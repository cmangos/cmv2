// SPDX-License-Identifier: MIT
// What the commands write, and the passwords they read. One file per system: TerminalPosix.cpp, TerminalWindows.cpp.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <memory>
#include <optional>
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

// A password: on a terminal, typed without being shown (twice when `confirm`); else one line of stdin.
[[nodiscard]] cm::expected<std::string, std::string> read_password(std::string_view prompt, bool confirm);

// --- Its parts ---

inline constexpr std::size_t max_password_line = 1024; // far above any password a client can type

// A line typed key by key, as the terminal does it: backspace, Ctrl-U (all of it), Ctrl-C and Ctrl-D (given up).
class HiddenLine
{
public:
    enum class State : std::uint8_t
    {
        typing,
        done,
        given_up,
    };
    State feed(char byte);
    [[nodiscard]] std::string const& text() const noexcept { return m_text; }
    [[nodiscard]] bool too_long() const noexcept { return m_too_long; }

private:
    std::string m_text;
    bool m_too_long = false;
};

// The keys of the terminal on stdin, one at a time and not shown, while this object lives.
class HiddenKeys
{
public:
    // Nothing when stdin is not a terminal.
    [[nodiscard]] static std::unique_ptr<HiddenKeys> open();
    HiddenKeys(HiddenKeys const&) = delete;
    HiddenKeys& operator=(HiddenKeys const&) = delete;
    ~HiddenKeys();

    // The next key, as UTF-8 (or a part of it); nothing at the end of the input.
    [[nodiscard]] std::optional<std::string> next();

private:
    struct Saved;
    explicit HiddenKeys(std::unique_ptr<Saved> saved);
    std::unique_ptr<Saved> m_saved;
};

} // namespace cm::cli
