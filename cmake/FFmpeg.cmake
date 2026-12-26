# Build only the components used by the local M4A and MP3 reader. Static linking keeps
# the plug-in bundles self-contained. Release assets include this exact source archive.
include(ExternalProject)
include(ProcessorCount)
ProcessorCount(ffmpeg_jobs)
if(NOT ffmpeg_jobs)
    set(ffmpeg_jobs 1)
endif()

set(JUSTSTEM_FFMPEG_ARCHIVE ffmpeg-8.1.4.tar.xz)
set(JUSTSTEM_FFMPEG_DOWNLOAD_DIR "${CMAKE_BINARY_DIR}/ffmpeg-download")

if(MSVC)
    set(JUSTSTEM_MSYS2_ROOT "C:/msys64" CACHE PATH "MSYS2 used to build FFmpeg with MSVC")
    find_program(ffmpeg_sh bash HINTS "${JUSTSTEM_MSYS2_ROOT}/usr/bin" NO_DEFAULT_PATH REQUIRED)
    find_program(ffmpeg_make make HINTS "${JUSTSTEM_MSYS2_ROOT}/usr/bin" NO_DEFAULT_PATH REQUIRED)
    # Keep quotes out of ExternalProject_Add's generated command scripts by running via a tiny wrapper.
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/ffmpeg-run.sh"
        CONTENT [=[#!/bin/sh
export PATH="$PATH:/usr/bin"
exec "$@"
]=]
        @ONLY NEWLINE_STYLE LF)
    set(ffmpeg_shell "${ffmpeg_sh}" "${CMAKE_BINARY_DIR}/ffmpeg-run.sh")
    # Use MSYS2's own shell (avoiding Git-for-Windows sh/awk cross-runtime backslash mangling) and
    # skip per-file .d generation (not needed for a fresh ExternalProject build; halves MSVC compile time).
    set(ffmpeg_make_args SHELL=/usr/bin/sh CCDEP=: CXXDEP=: ASDEP=: HOSTCCDEP=:)
    set(ffmpeg_platform --toolchain=msvc --arch=x86_64 --disable-x86asm
        "--extra-cflags=$<IF:$<CONFIG:Debug>,-MTd,-MT>")
    set(ffmpeg_prefix "")
    set(ffmpeg_suffix ".lib")
else()
    find_program(ffmpeg_sh sh REQUIRED)
    find_program(ffmpeg_make NAMES gmake make REQUIRED)
    set(ffmpeg_shell)
    set(ffmpeg_make_args)
    set(ffmpeg_prefix lib)
    set(ffmpeg_suffix ".a")
    if(APPLE)
        set(ffmpeg_platform --arch=${CMAKE_OSX_ARCHITECTURES} --cc=${CMAKE_C_COMPILER}
            "--extra-cflags=-arch ${CMAKE_OSX_ARCHITECTURES} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET} -fvisibility=hidden"
            "--extra-ldflags=-arch ${CMAKE_OSX_ARCHITECTURES} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        set(ffmpeg_platform --cc=${CMAKE_C_COMPILER} --disable-x86asm --extra-cflags=-fvisibility=hidden)
    endif()
endif()

# CI can reuse an FFmpeg built earlier (the same pinned archive and options): pass the folder holding its
# include/ and lib/ (an earlier build's ffmpeg-install/<config>) and COPYING.GPLv3, and nothing is built.
# Single-configuration generators only; release builds don't use it, so they build FFmpeg from source and
# ship that source archive.
set(JUSTSTEM_FFMPEG_PREBUILT "" CACHE PATH "A finished FFmpeg install to link instead of building one (CI)")

if(JUSTSTEM_FFMPEG_PREBUILT AND EXISTS "${JUSTSTEM_FFMPEG_PREBUILT}/COPYING.GPLv3")
    set(ffmpeg_install "${JUSTSTEM_FFMPEG_PREBUILT}")
    set(ffmpeg_libraries "")
    foreach(component avformat avcodec swresample avutil)
        list(APPEND ffmpeg_libraries "${ffmpeg_install}/lib/${ffmpeg_prefix}${component}${ffmpeg_suffix}")
    endforeach()
    foreach(lib IN LISTS ffmpeg_libraries)
        if(NOT EXISTS "${lib}")
            message(FATAL_ERROR "JUSTSTEM_FFMPEG_PREBUILT is missing ${lib}")
        endif()
    endforeach()
    juststem_license("${ffmpeg_install}/COPYING.GPLv3" FFmpeg-COPYING.GPLv3)
    message(STATUS "Linking the prebuilt FFmpeg in ${ffmpeg_install}")
else()
    # ExternalProject runs file(MAKE_DIRECTORY ...) on BINARY_DIR and INSTALL_DIR at configure time
    # without evaluating $<CONFIG> (which is illegal in Windows paths). Use concrete directories instead.
    get_property(ffmpeg_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(ffmpeg_multi_config)
        set(ffmpeg_build_dir "${CMAKE_BINARY_DIR}/ffmpeg-build")
        set(ffmpeg_install "${CMAKE_BINARY_DIR}/ffmpeg-install")
    else()
        set(ffmpeg_config "${CMAKE_BUILD_TYPE}")
        if(NOT ffmpeg_config)
            set(ffmpeg_config "Release")
        endif()
        set(ffmpeg_build_dir "${CMAKE_BINARY_DIR}/ffmpeg-build/${ffmpeg_config}")
        set(ffmpeg_install "${CMAKE_BINARY_DIR}/ffmpeg-install/${ffmpeg_config}")
    endif()
    file(MAKE_DIRECTORY "${ffmpeg_build_dir}")

    set(ffmpeg_libraries "")
    foreach(component avformat avcodec swresample avutil)
        list(APPEND ffmpeg_libraries "${ffmpeg_install}/lib/${ffmpeg_prefix}${component}${ffmpeg_suffix}")
    endforeach()

    ExternalProject_Add(juststem_ffmpeg_build
        PREFIX "${CMAKE_BINARY_DIR}/ffmpeg"
        DOWNLOAD_DIR "${JUSTSTEM_FFMPEG_DOWNLOAD_DIR}"
        URL "https://ffmpeg.org/releases/${JUSTSTEM_FFMPEG_ARCHIVE}"
        URL_HASH SHA256=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        BINARY_DIR "${ffmpeg_build_dir}"
        INSTALL_DIR "${ffmpeg_install}"
        CONFIGURE_COMMAND ${ffmpeg_shell} "${ffmpeg_sh}" <SOURCE_DIR>/configure --prefix=<INSTALL_DIR>
            --enable-static --disable-shared --enable-pic --enable-gpl --enable-version3
            --disable-autodetect --disable-everything --disable-programs --disable-doc --disable-network
            --disable-avdevice --disable-avfilter --disable-swscale
            --enable-demuxer=mov,mp3 --enable-decoder=aac,mp3float --enable-protocol=file
            ${ffmpeg_platform}
        BUILD_COMMAND ${ffmpeg_shell} "${ffmpeg_make}" -r -j${ffmpeg_jobs} ${ffmpeg_make_args}
        INSTALL_COMMAND ${ffmpeg_shell} "${ffmpeg_make}" -r ${ffmpeg_make_args} install
        INSTALL_BYPRODUCTS ${ffmpeg_libraries}
        LOG_CONFIGURE ON LOG_BUILD ON LOG_INSTALL ON LOG_OUTPUT_ON_FAILURE ON)

    ExternalProject_Get_Property(juststem_ffmpeg_build SOURCE_DIR)
    juststem_license("${SOURCE_DIR}/COPYING.GPLv3" FFmpeg-COPYING.GPLv3)
endif()

add_library(juststem_ffmpeg INTERFACE)
if(TARGET juststem_ffmpeg_build)
    add_dependencies(juststem_ffmpeg juststem_ffmpeg_build)
endif()
target_include_directories(juststem_ffmpeg SYSTEM INTERFACE "${ffmpeg_install}/include")
target_link_libraries(juststem_ffmpeg INTERFACE ${ffmpeg_libraries})
if(MSVC)
    target_link_libraries(juststem_ffmpeg INTERFACE bcrypt)
elseif(APPLE)
    target_link_libraries(juststem_ffmpeg INTERFACE "-framework CoreFoundation" "-framework CoreVideo" "-framework CoreMedia")
else()
    find_package(Threads REQUIRED)
    target_link_libraries(juststem_ffmpeg INTERFACE Threads::Threads m ${CMAKE_DL_LIBS})
endif()
