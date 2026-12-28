// SPDX-License-Identifier: MIT
// The service manager's readiness protocol, written by hand (no libsystemd): when cm runs under systemd with
// Type=notify, $NOTIFY_SOCKET names a datagram socket; "READY=1", "STATUS=...", "STOPPING=1" are sent there. Without
// the variable, nothing is sent. The variable is removed from the environment at once, so that the services the supervisor
// launches never inherit it (systemd would ignore them anyway: NotifyAccess=main).
#pragma once

#include <string>
#include <string_view>

namespace cm::centre
{

class Notify
{
public:
    // Reads and unsets $NOTIFY_SOCKET.
    Notify();

    [[nodiscard]] bool active() const noexcept { return !m_socket.empty(); }
    // One datagram of "KEY=value" lines; false if it could not be sent (or there is no service manager).
    bool send(std::string_view state) const;

    bool ready(std::string_view status) const;
    bool status(std::string_view status) const;
    bool stopping(std::string_view status) const;

private:
    std::string m_socket; // a path, or "@name" for the abstract namespace
};

} // namespace cm::centre
