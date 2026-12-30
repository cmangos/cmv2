// SPDX-License-Identifier: MIT
#include "terrain/Mapping.h"

#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cm::terrain
{

Mapping::Mapping(Mapping&& other) noexcept : m_data{std::exchange(other.m_data, nullptr)}, m_size{std::exchange(other.m_size, 0)} {}

Mapping& Mapping::operator=(Mapping&& other) noexcept
{
    if (this != &other)
    {
        close();
        m_data = std::exchange(other.m_data, nullptr);
        m_size = std::exchange(other.m_size, 0);
    }
    return *this;
}

#ifdef _WIN32

cm::expected<Mapping, std::string> Mapping::open(std::filesystem::path const& path)
{
    auto const fail = [] { return cm::unexpected(std::system_category().message(static_cast<int>(GetLastError()))); };
    HANDLE const file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return fail();
    Mapping out;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) == 0)
    {
        auto error = fail();
        CloseHandle(file);
        return error;
    }
    if (size.QuadPart != 0)
    {
        HANDLE const mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        void const* const data = mapping != nullptr ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
        if (data == nullptr)
        {
            auto error = fail();
            if (mapping != nullptr)
                CloseHandle(mapping);
            CloseHandle(file);
            return error;
        }
        CloseHandle(mapping); // the view keeps it
        out.m_data = static_cast<std::uint8_t const*>(data);
        out.m_size = static_cast<std::size_t>(size.QuadPart);
    }
    CloseHandle(file);
    return out;
}

void Mapping::close() noexcept
{
    if (m_data != nullptr)
        UnmapViewOfFile(m_data);
    m_data = nullptr;
    m_size = 0;
}

#else

cm::expected<Mapping, std::string> Mapping::open(std::filesystem::path const& path)
{
    auto const fail = [](int error) { return cm::unexpected(std::generic_category().message(error)); };
    int const file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK); // a pipe would wait for who writes
    if (file < 0)
        return fail(errno);
    struct stat state{};
    int error = ::fstat(file, &state) != 0 ? errno : 0;
    if (error == 0 && !S_ISREG(state.st_mode))
        error = S_ISDIR(state.st_mode) ? EISDIR : EINVAL;
    Mapping out;
    if (error == 0 && state.st_size > 0)
    {
        void* const data = ::mmap(nullptr, static_cast<std::size_t>(state.st_size), PROT_READ, MAP_SHARED, file, 0);
        if (data == MAP_FAILED)
            error = errno;
        else
        {
            out.m_data = static_cast<std::uint8_t const*>(data);
            out.m_size = static_cast<std::size_t>(state.st_size);
        }
    }
    ::close(file); // what is seen of it stays
    if (error != 0)
        return fail(error);
    return out;
}

void Mapping::close() noexcept
{
    if (m_data != nullptr)
        ::munmap(const_cast<std::uint8_t*>(m_data), m_size);
    m_data = nullptr;
    m_size = 0;
}

#endif

} // namespace cm::terrain
