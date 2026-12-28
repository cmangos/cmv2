# SPDX-License-Identifier: MIT
# The web service, `cm web`: the administration page of the server. Its accounts (db), the service itself (server). The page is
# made apart, in web/ at the root: it needs Node.js, nothing here does.
add_subdirectory(db)
add_subdirectory(server)
