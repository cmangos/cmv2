# SPDX-License-Identifier: MIT
# Does a blow land, and what does it do: numbers in, numbers out, chance itself a number given. No world, no database, no
# network, no clock. Who strikes and who is struck are only numbers: a player's come from game/stats.
#   Table.h    a weapon's strike: missed, dodged, parried, glancing, blocked, critical, crushing or plain
#   Magic.h    a spell: missed or not, resisted in part or whole, critical
#   Damage.h   what is left of the damage: armour, block, critical, resilience, what is absorbed
#   PowerShares.h  what the power of its caster adds to each effect of a spell
#   Rage.h     the rage it gives, and the next strike that a parry brings sooner
add_library(cm_game_combat STATIC Breaks.cpp Damage.cpp Magic.cpp PowerShares.cpp Rage.cpp Table.cpp)
add_library(cm::game_combat ALIAS cm_game_combat)
target_include_directories(cm_game_combat PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_combat PUBLIC cm::gamedata cm::link PRIVATE cm_warnings)
target_compile_features(cm_game_combat PUBLIC cxx_std_23)

cm_add_test(cm_game_combat_tests DOMAINS combat game
    SOURCES tests/DamageTests.cpp tests/MagicTests.cpp tests/Main.cpp tests/PowerSharesTests.cpp tests/RageTests.cpp tests/TableTests.cpp
    LIBS cm::game_combat)
