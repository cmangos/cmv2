# SPDX-License-Identifier: MIT
# What the server takes from the client's data, client.db (made by cm_extract, read only), and keeps in memory.
#   Description.h                 how a table is described: a structure and its columns
#   ClientData.h, Table.h         the database read, once; a table in memory
#   Characters.h, Spells.h        the tables, by theme
add_library(cm_gamedata STATIC ClientData.cpp)
add_library(cm::gamedata ALIAS cm_gamedata)
target_include_directories(cm_gamedata PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_gamedata PUBLIC cm::bytes cm::link PRIVATE cm::extract_manifest cm::paths cm::store cm_warnings)
target_compile_features(cm_gamedata PUBLIC cxx_std_23)

# On databases cm_extract makes from small clients of the tests.
cm_add_test(cm_gamedata_tests DOMAINS gamedata TIMEOUT 300
    SOURCES tests/ClientDataTests.cpp tests/Main.cpp tests/TableTests.cpp
    LIBS cm::gamedata cm::extract_db cm::extract_manifest cm::link cm::paths cm::store cm::bzip2 cm::zlib)
