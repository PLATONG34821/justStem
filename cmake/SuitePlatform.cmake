# Shared by the just plug-ins: edit justAudio/shared/cmake/SuitePlatform.cmake, then run python3 shared/sync.py.
# What project() needs to know, so include this before it: the languages, and on macOS the oldest version supported
# (a project whose libraries need a newer one sets SUITE_MACOS_MINIMUM first; say the same in its README).
set(SUITE_LANGUAGES C CXX)
if(NOT SUITE_MACOS_MINIMUM)
    set(SUITE_MACOS_MINIMUM 12.0)
endif()
if(CMAKE_HOST_APPLE)
    # Always set, so that a build folder made before this never keeps another version in its cache.
    set(CMAKE_OSX_DEPLOYMENT_TARGET "${SUITE_MACOS_MINIMUM}" CACHE STRING "Minimum macOS version" FORCE)
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Build architecture on Apple" FORCE)
    endif()
    # JUCE's macOS sources. Elsewhere, enabling Objective-C makes CMake probe clang's defaults for it, which fails
    # with MSVC's bundled Clang ("CMAKE_OBJC_STANDARD_COMPUTED_DEFAULT should be set for Clang").
    list(APPEND SUITE_LANGUAGES OBJC OBJCXX)
endif()
