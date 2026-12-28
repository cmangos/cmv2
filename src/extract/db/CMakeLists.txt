# SPDX-License-Identifier: MIT
# client.db: the tables of the client and their texts, for the three versions and every language (Database.h).
add_library(cm_extract_db STATIC Database.cpp Tables.cpp Texts.cpp
    tables/Characters.cpp tables/Creatures.cpp tables/Curves.cpp tables/Items.cpp tables/Rules.cpp tables/Spells.cpp tables/World.cpp)
add_library(cm::extract_db ALIAS cm_extract_db)
target_link_libraries(cm_extract_db PUBLIC cm::extract_client cm::store
    PRIVATE cm::extract_manifest cm::link cm::paths cm_warnings)
target_compile_definitions(cm_extract_db PRIVATE CM_VERSION="${PROJECT_VERSION}")
target_compile_features(cm_extract_db PUBLIC cxx_std_23)

cm_add_test(cm_extract_db_tests DOMAINS extract
    SOURCES tests/Main.cpp tests/DatabaseTests.cpp tests/TablesTests.cpp tests/TextsTests.cpp
    LIBS cm::extract_db cm::paths cm::extract_manifest cm::link cm::bzip2 cm::zlib)
