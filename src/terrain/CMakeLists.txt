# SPDX-License-Identifier: MIT
# The ground, the water and the areas of the maps, as cm_extract takes them from the client (src/extract/terrain).
#   Format.h       the file of a map, and the grid of the world
#   TerrainFile.h  its writer, for cm_extract
#   Terrain.h      its reader: what is at a point
#   Terrains.h     those of a version of the game, for a server: whatever lacks, it runs, and says it
#   Scenery.h      where the buildings and the objects of the client's files stand on a map: the floors, the walls that hide, their water
#   Models.h       what they are, each once, for all the maps
#   SceneryFile.h  the writer of both, for cm_extract
#   Objects.h      what stops a body of the game's own objects (doors, chests, ships), by their display; ObjectsFile.h its writer
#   Tree.h         how what is on the way of a segment is found
#   Mapping.h      a file seen in memory without being read, its pages shared between the processes (Linux, Windows, macOS)
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake") # zlib: the files' CRC-32

add_library(cm_terrain STATIC Mapping.cpp Models.cpp Objects.cpp Scenery.cpp SceneryFile.cpp Terrain.cpp TerrainFile.cpp Terrains.cpp Tree.cpp)
add_library(cm::terrain ALIAS cm_terrain)
target_include_directories(cm_terrain PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_terrain PUBLIC cm::bytes cm::link PRIVATE cm::extract_manifest cm::paths cm::zlib cm_warnings)
target_compile_features(cm_terrain PUBLIC cxx_std_23)
# The files are the same whatever system made them: a product and a sum are never made one, rounded once (what Clang and GCC do where the
# processor can, as those of Apple). Visual Studio does not do it by itself.
if(NOT MSVC)
    target_compile_options(cm_terrain PUBLIC -ffp-contract=off)
endif()

# On files made by the tests; on those of real clients too if CM_REAL_CLIENT_DATA says where cm_extract wrote them.
cm_add_test(cm_terrain_tests DOMAINS terrain
    SOURCES tests/Main.cpp tests/ObjectsTests.cpp tests/RealTerrainTests.cpp tests/SceneryTests.cpp tests/TerrainTests.cpp tests/TerrainsTests.cpp
    LIBS cm::terrain cm::extract_manifest cm::paths cm::zlib)

# The reader on any bytes (their checksum put right, so that the rest is reached).
cm_add_fuzzer(cm_terrain_fuzz SOURCES fuzz/FuzzTerrain.cpp LIBS cm::terrain cm::zlib)
cm_add_fuzzer(cm_terrain_fuzz_objects SOURCES fuzz/FuzzObjects.cpp LIBS cm::terrain cm::zlib)
cm_add_fuzzer(cm_terrain_fuzz_scenery SOURCES fuzz/FuzzScenery.cpp LIBS cm::terrain cm::zlib)
