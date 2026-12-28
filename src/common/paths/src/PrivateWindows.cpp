// SPDX-License-Identifier: MIT
#include "Private.h"

#include <cm/paths/Private.h>

#include <array>
#include <cstdlib>
#include <memory>
#include <system_error>
#include <type_traits>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <aclapi.h>
#include <sddl.h>

namespace cm::paths
{

namespace
{

std::string last_error(std::string_view what, std::filesystem::path const& path)
{
    return detail::system_error(what, path, static_cast<int>(::GetLastError()));
}

struct Freed
{
    void operator()(void* memory) const noexcept { ::LocalFree(memory); }
};
template <class T>
using Local = std::unique_ptr<T, Freed>;

// The user of this program, as text; empty when the system does not say.
std::wstring user_sid()
{
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    alignas(TOKEN_USER) std::array<unsigned char, 256> buffer{};
    DWORD size = 0;
    wchar_t* text = nullptr;
    bool const known = ::GetTokenInformation(token, TokenUser, buffer.data(), static_cast<DWORD>(buffer.size()), &size) != 0 &&
                       ::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER const*>(buffer.data())->User.Sid, &text) != 0;
    ::CloseHandle(token);
    Local<wchar_t> const owned{text};
    return known ? std::wstring{text} : std::wstring{};
}

// This user, the system and the administrators, nobody else; what is made in such a folder is the same.
Local<void> owner_only()
{
    auto const user = user_sid();
    PSECURITY_DESCRIPTOR out = nullptr;
    if (!user.empty())
        ::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            (L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;" + user + L")").c_str(), SDDL_REVISION_1, &out, nullptr);
    return Local<void>{out};
}

struct Closed
{
    void operator()(HANDLE handle) const noexcept { ::CloseHandle(handle); }
};
using Handle = std::unique_ptr<std::remove_pointer_t<HANDLE>, Closed>;

// The file or the folder itself, whatever it is: the file of a socket cannot be opened in the usual way. Empty: GetLastError().
Handle open_rights(std::filesystem::path const& path, DWORD access)
{
    HANDLE const file = ::CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    return Handle{file == INVALID_HANDLE_VALUE ? nullptr : file};
}

} // namespace

namespace detail
{

cm::expected<void, std::string> write_new(std::filesystem::path const& path, std::string_view content)
{
    auto const rights = owner_only();
    SECURITY_ATTRIBUTES attributes{sizeof attributes, rights.get(), FALSE};
    if (!rights)
        return cm::unexpected(last_error("cannot protect", path));
    HANDLE const file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return cm::unexpected(last_error("cannot create", path));
    DWORD written = 0;
    bool const whole = ::WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) != 0 &&
                       written == content.size() && ::FlushFileBuffers(file) != 0;
    auto const wrong = whole ? std::string{} : last_error("cannot write", path);
    ::CloseHandle(file);
    if (whole)
        return {};
    ::DeleteFileW(path.c_str());
    return cm::unexpected(wrong);
}

cm::expected<bool, std::string> put(std::filesystem::path const& file, std::filesystem::path const& name, bool replace)
{
    if (::MoveFileExW(file.c_str(), name.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0U)))
        return true;
    auto const error = ::GetLastError();
    if (!replace && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS))
        return false;
    return cm::unexpected(system_error("cannot write", name, static_cast<int>(error)));
}

cm::expected<void, std::string> new_dir(std::filesystem::path const& dir)
{
    auto const rights = owner_only();
    SECURITY_ATTRIBUTES attributes{sizeof attributes, rights.get(), FALSE};
    if (!rights || (!::CreateDirectoryW(dir.c_str(), &attributes) && ::GetLastError() != ERROR_ALREADY_EXISTS))
        return cm::unexpected(last_error("cannot create", dir));
    return {};
}

} // namespace detail

bool open_to_others(std::filesystem::path const& path)
{
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    auto const file = open_rights(path, READ_CONTROL);
    if (!file || ::GetSecurityInfo(file.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &list, nullptr, &descriptor) != ERROR_SUCCESS)
        return false; // it does not exist
    Local<void> const owned{descriptor};
    if (list == nullptr)
        return true; // everybody
    auto const user = user_sid();
    for (DWORD i = 0; i < list->AceCount; ++i)
    {
        void* entry = nullptr;
        if (!::GetAce(list, i, &entry) || static_cast<ACE_HEADER const*>(entry)->AceType != ACCESS_ALLOWED_ACE_TYPE)
            continue;
        PSID const who = &static_cast<ACCESS_ALLOWED_ACE*>(entry)->SidStart;
        wchar_t* text = nullptr;
        ::ConvertSidToStringSidW(who, &text);
        Local<wchar_t> const owned_text{text};
        if (!::IsWellKnownSid(who, WinLocalSystemSid) && !::IsWellKnownSid(who, WinBuiltinAdministratorsSid) &&
            !::IsWellKnownSid(who, WinCreatorOwnerSid) && (text == nullptr || user != text))
            return true;
    }
    return false;
}

cm::expected<void, std::string> make_private(std::filesystem::path const& path)
{
    auto const rights = owner_only();
    BOOL present = FALSE;
    BOOL by_default = FALSE;
    PACL list = nullptr;
    if (!rights || !::GetSecurityDescriptorDacl(rights.get(), &present, &list, &by_default))
        return cm::unexpected(last_error("cannot protect", path));
    auto const file = open_rights(path, READ_CONTROL | WRITE_DAC);
    if (!file)
        return cm::unexpected(last_error("cannot open", path));
    auto const error = ::SetSecurityInfo(file.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
        nullptr, list, nullptr);
    if (error != ERROR_SUCCESS)
        return cm::unexpected(detail::system_error("cannot take from the other users", path, static_cast<int>(error)));
    return {};
}

cm::expected<std::filesystem::path, std::string> shared_dir()
{
    auto const user = user_sid();
    auto const* const common = std::getenv("ProgramData");
    if (user.empty() || common == nullptr)
        return cm::unexpected(std::string{"the system does not say who this user is, or where the common data goes"});
    auto dir = std::filesystem::path{common} / (L"cm-" + user);
    if (auto const made = detail::new_dir(dir); !made)
        return cm::unexpected(made.error());
    std::error_code error;
    if (!std::filesystem::is_directory(dir, error) || open_to_others(dir))
        return cm::unexpected(dir.string() + " is not a private folder of this user");
    return dir;
}

} // namespace cm::paths
