// SPDX-License-Identifier: MIT
#include <cm/link/Idempotent.h>

#include <algorithm>

namespace cm::link
{

std::uint64_t IdempotencyKeys::next() noexcept
{
    auto const now = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    auto last = m_last.load();
    std::uint64_t key = 0;
    do
        key = std::max(last + 1, now);
    while (!m_last.compare_exchange_weak(last, key));
    return key;
}

} // namespace cm::link
