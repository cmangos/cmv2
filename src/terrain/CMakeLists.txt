# SPDX-License-Identifier: MIT
# The ground, the water and the areas of the maps, as cm_extract takes them from the client (src/extract/terrain).
#   Format.h       the file of a map, and the grid of the world
#   TerrainFile.h  its writer, for cm_extract
#   Terrain.h      its reader: what is at a point
#   Terrains.h     those of a version of the game, for a server: whatever lacks, it runs, and says it
#   Mapping.h      a file seen in memory without being read, its pages shared between the processes (Linux, Windows, macOS)
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake") # zlib: the files' CRC-32

add_library(cm_terrain STATIC Mapping.cpp Terrain.cpp TerrainFile.cpp Terrains.cpp)
add_library(cm::terrain ALIAS cm_terrain)
target_include_directories(cm_terrain PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_terrain PUBLIC cm::bytes cm::link PRIVATE cm::extract_manifest cm::paths cm::zlib cm_warnings)
target_compile_features(cm_terrain PUBLIC cxx_std_23)

# On files made by the tests; on those of real clients too if CM_REAL_CLIENT_DATA says where cm_extract wrote them.
cm_add_test(cm_terrain_tests DOMAINS terrain
    SOURCES tests/Main.cpp tests/RealTerrainTests.cpp tests/TerrainTests.cpp tests/TerrainsTests.cpp
    LIBS cm::terrain cm::extract_manifest cm::paths cm::zlib)

# The reader on any bytes (their checksum put right, so that the rest is reached).
cm_add_fuzzer(cm_terrain_fuzz SOURCES fuzz/FuzzTerrain.cpp LIBS cm::terrain cm::zlib)
