// SPDX-License-Identifier: MIT
// A window that closes (or a session that ends) on Windows. The system calls the program, then ends it a few seconds later,
// finished or not, or as soon as the call returns: the call is held here while the program stops. Elsewhere it is a signal like
// the others (SIGHUP), and this does nothing.
#pragma once

#include <functional>

namespace cm::centre
{

class CloseWatch
{
public:
    // On a thread of the system: `on_close` at once; `on_urgent` when the program is still there 3 seconds later, as little time
    // is left then. Both quick. One per program, for as long as the program must not be ended.
    CloseWatch(std::function<void()> on_close, std::function<void()> on_urgent);
    CloseWatch(CloseWatch const&) = delete;
    CloseWatch& operator=(CloseWatch const&) = delete;
    ~CloseWatch(); // NOLINT(performance-trivially-destructible): on Windows. The program is done: the system may end it
};

} // namespace cm::centre
