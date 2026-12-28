# SPDX-License-Identifier: MIT
# cm_extract, a program apart: what the server and its administration page need of the user's own client.
#   client/    the client as it opens itself: its archives (Mpq.h), its files (ClientFiles.h), its tables (Table.h). Only read.
#   manifest/  where what is made is, and what it was made from: for the programs that read it too
#   Part.h     what each part that makes something is given
#   db/        client.db: its tables and their texts
#   images/    its pictures as PNG files
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake")
add_subdirectory(client)
add_subdirectory(manifest)
add_subdirectory(db)
add_subdirectory(images)
