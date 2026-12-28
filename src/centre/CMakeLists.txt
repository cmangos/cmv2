# SPDX-License-Identifier: MIT
# The centre: the supervisor (Run, Centre, its database, its commands) and what its three services have in common (Service).
add_library(cm_centre STATIC Centre.cpp Commands.cpp Database.cpp Notify.cpp)
add_library(cm::centre ALIAS cm_centre)
target_include_directories(cm_centre PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_centre PUBLIC cm::admin cm::link cm::log cm::paths cm::store cm::supervise PRIVATE cm_warnings)
