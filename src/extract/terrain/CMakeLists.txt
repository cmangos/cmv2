# SPDX-License-Identifier: MIT
# The terrain part: the client's files of the world (WorldFiles.h) and its models (ModelFiles.h), and what is kept of them for the server
# (Terrain.cpp, Scenery.cpp; the formats are in src/terrain). The objects part, of the same models: what stops a body of the doors, the
# chests, the ships (Objects.cpp).
add_library(cm_extract_terrain STATIC ModelFiles.cpp Objects.cpp Scenery.cpp Terrain.cpp WholeModels.cpp WorldFiles.cpp)
add_library(cm::extract_terrain ALIAS cm_extract_terrain)
target_include_directories(cm_extract_terrain PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_extract_terrain PUBLIC cm::extract_client cm::terrain
    PRIVATE cm::extract_images cm::extract_manifest cm::paths cm_warnings) # images: its Making.h, the work shared between threads
target_compile_features(cm_extract_terrain PUBLIC cxx_std_23)

# On small clients made by the tests (WorldFixture.h).
cm_add_test(cm_extract_terrain_tests DOMAINS extract terrain TIMEOUT 300
    SOURCES tests/Main.cpp tests/ModelFilesTests.cpp tests/ObjectsPartTests.cpp tests/SceneryPartTests.cpp tests/TerrainPartTests.cpp tests/WorldFilesTests.cpp
    LIBS cm::extract_terrain cm_extract_core cm::extract_db cm::extract_manifest cm::paths cm::store cm::bzip2 cm::zlib)
cm_add_fuzzer(cm_extract_fuzz_world SOURCES fuzz/FuzzWorld.cpp LIBS cm::extract_terrain)
cm_add_fuzzer(cm_extract_fuzz_models SOURCES fuzz/FuzzModels.cpp LIBS cm::extract_terrain)
