# SPDX-License-Identifier: MIT
# cm_extract, a program apart: what the server and its administration page need of the user's own client.
#   client/    the client as it opens itself: its archives (Mpq.h), its files (ClientFiles.h), its tables (Table.h). Only read.
#   manifest/  where what is made is, and what it was made from: for the programs that read it too
#   Part.h     what each part that makes something is given
#   db/, images/  the parts: client.db, the tables and their texts; the icons and the painted maps
#   terrain/   the ground, the water and the areas of the maps
#   Parts.cpp  the parts there are; Extract.h: how they are made and put in their place; CommandLine.h, Main.cpp: the program
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake")
include("${PROJECT_SOURCE_DIR}/cmake/CmBoost.cmake")
find_package(OpenSSL 3 REQUIRED GLOBAL) # SHA-256
find_package(Threads REQUIRED)
add_subdirectory(client)
add_subdirectory(manifest)
add_subdirectory(db)
add_subdirectory(images)
add_subdirectory(terrain)

add_library(cm_extract_core STATIC CommandLine.cpp Extract.cpp Parts.cpp)
target_include_directories(cm_extract_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(cm_extract_core PRIVATE CM_VERSION="${PROJECT_VERSION}")
target_link_libraries(cm_extract_core PUBLIC cm::extract_client cm::extract_manifest
    PRIVATE cm::extract_db cm::extract_images cm::extract_terrain cm::boost cm::paths OpenSSL::Crypto Threads::Threads cm_warnings)

add_executable(cm_extract Main.cpp)
cm_program(cm_extract)
target_link_libraries(cm_extract PRIVATE cm_extract_core cm::cli cm::paths cm_warnings)

# On small clients made by the tests (client/tests/ClientFixture.h).
cm_add_test(cm_extract_tests DOMAINS extract TIMEOUT 300 SOURCES tests/ExtractTests.cpp tests/PartTests.cpp tests/CommandLineTests.cpp
    LIBS cm_extract_core cm::extract_db cm::store cm::paths cm::bzip2 cm::zlib)
if(CM_TESTS)
    add_test(NAME cm_extract_prints_its_version COMMAND cm_extract --version)
    set_tests_properties(cm_extract_prints_its_version PROPERTIES LABELS extract TIMEOUT 10
        PASS_REGULAR_EXPRESSION "^cm_extract ${PROJECT_VERSION}[\r\n]+$")
endif()
