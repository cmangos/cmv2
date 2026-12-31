# SPDX-License-Identifier: MIT
# Where something that follows a path is, at any moment, as the clients work it out by themselves: numbers in, numbers out. No world, no database, no
# network, no clock.
#   Point.h      a place
#   Curve.h      a path of the server's: how long it takes, where a unit is on it
#   ShipPath.h   the way of a ship or a zeppelin, from map to map, with its stops
#   LiftPath.h   the way of an elevator, of a tram
add_library(cm_game_movement STATIC Curve.cpp LiftPath.cpp ShipPath.cpp)
add_library(cm::game_movement ALIAS cm_game_movement)
target_include_directories(cm_game_movement PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_movement PRIVATE cm_warnings)
target_compile_features(cm_game_movement PUBLIC cxx_std_23)
if(NOT MSVC)
    # Each operation rounded, as in the clients: a multiplication and an addition made one would put a ship out of step with them.
    target_compile_options(cm_game_movement PRIVATE -ffp-contract=off)
endif()

# On paths invented here: those of the clients are looked at by the tests of gamedata, where one has them.
cm_add_test(cm_game_movement_tests DOMAINS movement game
    SOURCES tests/Main.cpp tests/CurveTests.cpp tests/LiftPathTests.cpp tests/ShipPathTests.cpp
    LIBS cm::game_movement)
