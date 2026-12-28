# SPDX-License-Identifier: MIT
# Copies the built administration page, if it was built: FROM, TO. The files of an earlier one go.
if(NOT EXISTS "${FROM}/index.html")
    return()
endif()
file(REMOVE_RECURSE "${TO}")
file(COPY "${FROM}/" DESTINATION "${TO}")
