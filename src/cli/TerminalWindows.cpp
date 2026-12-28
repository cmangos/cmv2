// SPDX-License-Identifier: MIT
#include "cli/Terminal.h"

#include <algorithm>

#include <io.h>
#include <windows.h>

namespace cm::cli
{

namespace
{

std::wstring to_wide(std::string_view text)
{
    auto const size = static_cast<int>(text.size());
    std::wstring out(static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()));
    return out;
}

std::string to_utf8(std::wstring_view text)
{
    auto const size = static_cast<int>(text.size());
    std::string out(static_cast<std::size_t>(::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr)), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

} // namespace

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

struct HiddenKeys::Saved
{
    HANDLE console = nullptr;
    DWORD mode = 0;
};

std::unique_ptr<HiddenKeys> HiddenKeys::open()
{
    auto saved = std::make_unique<Saved>();
    saved->console = ::GetStdHandle(STD_INPUT_HANDLE);
    if (::GetConsoleMode(saved->console, &saved->mode) == 0)
        return nullptr;
    // Ctrl-C comes as a key: it would end us with the console left like this.
    if (::SetConsoleMode(saved->console, saved->mode & ~static_cast<DWORD>(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT)) == 0)
        return nullptr;
    return std::unique_ptr<HiddenKeys>{new HiddenKeys{std::move(saved)}};
}

HiddenKeys::HiddenKeys(std::unique_ptr<Saved> saved) : m_saved(std::move(saved)) {}

HiddenKeys::~HiddenKeys()
{
    ::SetConsoleMode(m_saved->console, m_saved->mode);
}

std::optional<std::string> HiddenKeys::next()
{
    std::wstring key;
    do
    {
        wchar_t unit = 0;
        DWORD done = 0;
        if (::ReadConsoleW(m_saved->console, &unit, 1, &done, nullptr) == 0 || done == 0)
            return std::nullopt;
        key.push_back(unit);
    } while (key.size() == 1 && IS_HIGH_SURROGATE(key.front())); // the other half of the character follows
    return to_utf8(key);
}

} // namespace cm::cli
