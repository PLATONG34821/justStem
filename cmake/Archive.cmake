# Only ZIP with stored and deflate entries is used by the installer.
function(juststem_add_archive)
    find_package(ZLIB QUIET)
    if(NOT ZLIB_FOUND)
        set(ZLIB_BUILD_SHARED OFF)
        set(ZLIB_BUILD_TESTING OFF)
        set(ZLIB_INSTALL OFF)
        FetchContent_Declare(zlib
            URL https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.2
            URL_HASH SHA256=b99a0b86c0ba9360ec7e78c4f1e43b1cbdf1e6936c8fa0f6835c0cd694a495a1
            EXCLUDE_FROM_ALL)
        FetchContent_MakeAvailable(zlib)
        # Make libarchive's nested find_package(ZLIB) resolve the static target.
        file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config.cmake"
            "set(ZLIB_FOUND TRUE)\nset(ZLIB_INCLUDE_DIR \"${zlib_SOURCE_DIR};${zlib_BINARY_DIR}\")\nset(ZLIB_LIBRARIES zlibstatic)\n")
        file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config-version.cmake"
            "set(PACKAGE_VERSION 1.3.2)\nset(PACKAGE_VERSION_COMPATIBLE TRUE)\n")
        set(JUSTSTEM_ZLIB_LICENSE "${zlib_SOURCE_DIR}/LICENSE" PARENT_SCOPE)
    endif()

    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    foreach(feature IN ITEMS TAR CPIO CAT UNZIP TEST INSTALL WERROR ACL XATTR
            OPENSSL MD CNG LIBB2 LZ4 LZMA ZSTD BZip2 LIBXML2 BSDXML EXPAT WIN32_XMLLITE
            PCREPOSIX PCRE2POSIX)
        set(ENABLE_${feature} OFF)
    endforeach()
    FetchContent_Declare(libarchive
        URL https://codeload.github.com/libarchive/libarchive/tar.gz/refs/tags/v3.8.11
        URL_HASH SHA256=6e9560b2e0659ff688c5efb7717a68bb06b28ef65a69addcd6c424eaf9c319b1
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(libarchive)
    target_compile_definitions(archive_static INTERFACE LIBARCHIVE_STATIC)
    set(JUSTSTEM_ARCHIVE_LICENSE "${libarchive_SOURCE_DIR}/COPYING" PARENT_SCOPE)
endfunction()

juststem_add_archive()
