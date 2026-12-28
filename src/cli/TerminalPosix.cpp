// SPDX-License-Identifier: MIT
#include "cli/Terminal.h"

#include <cerrno>

#include <termios.h>
#include <unistd.h>

namespace cm::cli
{

bool put(std::FILE* out, std::string_view text)
{
    return std::fwrite(text.data(), 1, text.size(), out) == text.size() && std::fflush(out) == 0;
}

struct HiddenKeys::Saved
{
    termios settings{};
};

std::unique_ptr<HiddenKeys> HiddenKeys::open()
{
    auto saved = std::make_unique<Saved>();
    if (::isatty(STDIN_FILENO) == 0 || ::tcgetattr(STDIN_FILENO, &saved->settings) != 0)
        return nullptr;
    // Ctrl-C comes as a key: a signal would end us with the terminal left like this.
    termios quiet = saved->settings;
    quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON | ISIG);
    quiet.c_cc[VMIN] = 1;
    quiet.c_cc[VTIME] = 0;
    if (::tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet) != 0)
        return nullptr;
    return std::unique_ptr<HiddenKeys>{new HiddenKeys{std::move(saved)}};
}

HiddenKeys::HiddenKeys(std::unique_ptr<Saved> saved) : m_saved(std::move(saved)) {}

HiddenKeys::~HiddenKeys()
{
    ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &m_saved->settings);
}

std::optional<std::string> HiddenKeys::next()
{
    char byte = 0;
    auto got = ::read(STDIN_FILENO, &byte, 1);
    while (got < 0 && errno == EINTR)
        got = ::read(STDIN_FILENO, &byte, 1);
    return got == 1 ? std::optional{std::string(1, byte)} : std::nullopt;
}

} // namespace cm::cli
