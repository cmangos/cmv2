# SPDX-License-Identifier: MIT
# cm::zlib and cm::bzip2, for the archives of the client: those of the system, else downloaded.
# CMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON, CMAKE_DISABLE_FIND_PACKAGE_BZip2=ON: always downloaded.
include_guard(GLOBAL)

add_library(cm_zlib INTERFACE)
add_library(cm::zlib ALIAS cm_zlib)
add_library(cm_bzip2 INTERFACE)
add_library(cm::bzip2 ALIAS cm_bzip2)
include(FetchContent)

find_package(ZLIB QUIET GLOBAL)
if(ZLIB_FOUND)
    target_link_libraries(cm_zlib INTERFACE ZLIB::ZLIB)
else()
    message(STATUS "zlib: not found, 1.3.1 is downloaded, only once")
    enable_language(C)
    FetchContent_Declare(cm_zlib_files
        URL https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
        URL_HASH SHA256=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
        DOWNLOAD_EXTRACT_TIMESTAMP OFF
        SOURCE_SUBDIR nothing-to-build)
    FetchContent_MakeAvailable(cm_zlib_files)
    set(cm_zlib_dir "${cm_zlib_files_SOURCE_DIR}")
    # Without the functions on files (gz*): only the memory is read and written.
    add_library(cm_zlib_code STATIC EXCLUDE_FROM_ALL
        "${cm_zlib_dir}/adler32.c" "${cm_zlib_dir}/compress.c" "${cm_zlib_dir}/crc32.c" "${cm_zlib_dir}/deflate.c"
        "${cm_zlib_dir}/inffast.c" "${cm_zlib_dir}/inflate.c" "${cm_zlib_dir}/inftrees.c" "${cm_zlib_dir}/trees.c"
        "${cm_zlib_dir}/uncompr.c" "${cm_zlib_dir}/zutil.c")
    target_include_directories(cm_zlib_code SYSTEM PUBLIC "${cm_zlib_dir}")
    target_link_libraries(cm_zlib INTERFACE cm_zlib_code)
endif()

find_package(BZip2 QUIET GLOBAL)
if(BZIP2_FOUND OR BZip2_FOUND)
    target_link_libraries(cm_bzip2 INTERFACE BZip2::BZip2)
else()
    message(STATUS "bzip2: not found, 1.0.8 is downloaded, only once")
    enable_language(C)
    FetchContent_Declare(cm_bzip2_files
        URL https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz
        URL_HASH SHA256=ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269
        DOWNLOAD_EXTRACT_TIMESTAMP OFF)
    FetchContent_MakeAvailable(cm_bzip2_files)
    set(cm_bzip2_dir "${cm_bzip2_files_SOURCE_DIR}")
    add_library(cm_bzip2_code STATIC EXCLUDE_FROM_ALL
        "${cm_bzip2_dir}/blocksort.c" "${cm_bzip2_dir}/huffman.c" "${cm_bzip2_dir}/crctable.c" "${cm_bzip2_dir}/randtable.c"
        "${cm_bzip2_dir}/compress.c" "${cm_bzip2_dir}/decompress.c" "${cm_bzip2_dir}/bzlib.c")
    target_include_directories(cm_bzip2_code SYSTEM PUBLIC "${cm_bzip2_dir}")
    target_link_libraries(cm_bzip2 INTERFACE cm_bzip2_code)
endif()
