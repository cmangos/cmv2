// SPDX-License-Identifier: MIT
// The launch block parser on any input: never crashes; whatever parses writes back to a block that parses to the same
// value.
#include <cm/supervise/LaunchInfo.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::string_view const text{reinterpret_cast<const char*>(data), size};
    auto const info = cm::supervise::LaunchInfo::parse(text);
    if (!info)
        return 0;
    auto const written = info->to_string();
    if (!written)
        std::abort(); // a parsed block is always writable
    auto const again = cm::supervise::LaunchInfo::parse(*written);
    if (!again || !(*again == *info))
        std::abort();
    return 0;
}
