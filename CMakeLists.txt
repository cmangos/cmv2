# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)

project(cmv2
    VERSION 0.0.1
    DESCRIPTION "A World of Warcraft server"
    LANGUAGES CXX)

option(CM_TESTS "Build the tests" ON)
option(CM_FUZZ "Build the fuzz targets (clang + libFuzzer)" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

include(cmake/CmHelpers.cmake)

if(CM_TESTS)
    enable_testing()
endif()

# In the order of their dependencies.
add_subdirectory(src/common/bytes)
add_subdirectory(src/common/paths)
add_subdirectory(src/common/crypto)
add_subdirectory(src/common/log)
add_subdirectory(src/common/store)
add_subdirectory(src/common/link)
add_subdirectory(tools/schemagen)
add_subdirectory(src/common/supervise)
add_subdirectory(src/common/admin)
add_subdirectory(src/login)
add_subdirectory(src/rules)
add_subdirectory(src/vault)
add_subdirectory(src/game/client)
add_subdirectory(src/centre)
add_subdirectory(src/web)
add_subdirectory(src/cli)
add_subdirectory(src/terrain)
add_subdirectory(src/extract)
add_subdirectory(src/gamedata)
add_subdirectory(src/game/spells)
add_subdirectory(src/game/stats)
add_subdirectory(src/game/combat)
add_subdirectory(src/game/items)
add_subdirectory(src/game/movement)
add_subdirectory(src/game/talents)
add_subdirectory(src/game/rewards)
add_subdirectory(src/social)
add_subdirectory(src/relay)
add_subdirectory(src/map)
add_subdirectory(src/app)
