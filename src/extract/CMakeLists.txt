# SPDX-License-Identifier: MIT
# cm_extract, a program apart: what the server and its administration page need of the user's own client.
#   client/    the client as it opens itself: its archives (Mpq.h), its files (ClientFiles.h), its tables (Table.h). Only read.
#   Part.h     what each part that makes something is given
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake")
add_subdirectory(client)
