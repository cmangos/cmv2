# SPDX-License-Identifier: MIT
# The client's pictures as PNG files: its icons (Icons.cpp) and its painted maps (WorldMaps.cpp).
find_package(Threads REQUIRED)
add_library(cm_extract_images STATIC Blp.cpp Icons.cpp Image.cpp Making.cpp Png.cpp WorldMaps.cpp)
add_library(cm::extract_images ALIAS cm_extract_images)
target_include_directories(cm_extract_images PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_extract_images PUBLIC cm::extract_client PRIVATE cm::paths cm::zlib Threads::Threads cm_warnings)
target_compile_features(cm_extract_images PUBLIC cxx_std_23)

cm_add_test(cm_extract_images_tests DOMAINS extract
    SOURCES tests/Main.cpp tests/BlpTests.cpp tests/IconsTests.cpp tests/ImageTests.cpp tests/WorldMapsTests.cpp
    LIBS cm::extract_images cm::bzip2 cm::zlib)
cm_add_fuzzer(cm_extract_fuzz_blp SOURCES fuzz/FuzzBlp.cpp LIBS cm::extract_images)
