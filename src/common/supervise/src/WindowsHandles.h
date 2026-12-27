// SPDX-License-Identifier: MIT
#pragma once

#include <cm/supervise/Platform.h>

#include <memory>
#include <type_traits>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace cm::supervise
{

struct CloseHandleOf
{
    void operator()(HANDLE handle) const noexcept
    {
        if (handle != INVALID_HANDLE_VALUE)
            ::CloseHandle(handle);
    }
};
using Handle = std::unique_ptr<std::remove_pointer_t<HANDLE>, CloseHandleOf>;

// For platform::check_process, which tells how it ended.
void keep_child(platform::Pid pid, Handle process);

} // namespace cm::supervise
