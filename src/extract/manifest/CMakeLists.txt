# SPDX-License-Identifier: MIT
# What cm_extract made, read: for itself, and for the programs that use it.
add_library(cm_extract_manifest STATIC Manifest.cpp)
add_library(cm::extract_manifest ALIAS cm_extract_manifest)
target_include_directories(cm_extract_manifest PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_extract_manifest PUBLIC cm::bytes cm::link PRIVATE cm::paths cm_warnings)
target_compile_features(cm_extract_manifest PUBLIC cxx_std_23)

cm_add_test(cm_extract_manifest_tests DOMAINS extract SOURCES tests/ManifestTests.cpp LIBS cm::extract_manifest cm::paths)
