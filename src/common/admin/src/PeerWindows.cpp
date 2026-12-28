// SPDX-License-Identifier: MIT
#include "Peer.h"

#include <array>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <vector>

#include <winsock2.h>

#include <afunix.h>
#include <windows.h>

#ifndef IO_REPARSE_TAG_AF_UNIX
#define IO_REPARSE_TAG_AF_UNIX (0x80000023L)
#endif

namespace cm::admin
{

namespace
{

struct Closed
{
    void operator()(HANDLE handle) const noexcept { ::CloseHandle(handle); }
};
using Handle = std::unique_ptr<std::remove_pointer_t<HANDLE>, Closed>;

// TOKEN_USER of a process; empty when it is out of reach.
std::vector<std::max_align_t> user_of(HANDLE process)
{
    HANDLE opened = nullptr;
    if (!::OpenProcessToken(process, TOKEN_QUERY, &opened))
        return {};
    Handle const token{opened};
    DWORD size = 0;
    ::GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<std::max_align_t> out(size / sizeof(std::max_align_t) + 1);
    if (size == 0 || !::GetTokenInformation(token.get(), TokenUser, out.data(), size, &size))
        return {};
    return out;
}

PSID sid_of(std::vector<std::max_align_t> const& user) noexcept
{
    return reinterpret_cast<TOKEN_USER const*>(user.data())->User.Sid;
}

std::string utf8(wchar_t const* text)
{
    std::array<char, 1024> out{};
    if (::WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), static_cast<int>(out.size()), nullptr, nullptr) <= 1)
        return {};
    return out.data();
}

std::string user_name(PSID sid)
{
    std::array<wchar_t, 257> name{};
    std::array<wchar_t, 257> domain{};
    auto name_size = static_cast<DWORD>(name.size());
    auto domain_size = static_cast<DWORD>(domain.size());
    SID_NAME_USE kind{};
    std::string out;
    if (::LookupAccountSidW(nullptr, sid, name.data(), &name_size, domain.data(), &domain_size, &kind))
        out = utf8(name.data());
    return out.empty() ? "an unknown user" : out;
}

} // namespace

bool is_socket_file(std::filesystem::path const& path)
{
    WIN32_FIND_DATAW found{};
    HANDLE const search = ::FindFirstFileW(path.c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return false;
    ::FindClose(search);
    return (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && found.dwReserved0 == static_cast<DWORD>(IO_REPARSE_TAG_AF_UNIX);
}

PrivateByDefault::PrivateByDefault() noexcept = default;
PrivateByDefault::~PrivateByDefault() = default;

Peer peer_of(boost::asio::local::stream_protocol::socket::native_handle_type socket)
{
    ULONG id = 0;
    DWORD size = 0;
    if (::WSAIoctl(socket, SIO_AF_UNIX_GETPEERPID, nullptr, 0, &id, sizeof id, &size, nullptr, nullptr) != 0)
        return {own_user(), true};
    Handle const process{::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)};
    auto const theirs = process ? user_of(process.get()) : std::vector<std::max_align_t>{};
    auto const ours = user_of(::GetCurrentProcess());
    // Out of reach: a program of this user run as an administrator, or one that is gone. The rights of the file let it in.
    if (theirs.empty() || ours.empty())
        return {own_user(), true};
    return {user_name(sid_of(theirs)), ::EqualSid(sid_of(theirs), sid_of(ours)) != 0};
}

std::string own_user()
{
    auto const user = user_of(::GetCurrentProcess());
    return user.empty() ? "an unknown user" : user_name(sid_of(user));
}

} // namespace cm::admin
