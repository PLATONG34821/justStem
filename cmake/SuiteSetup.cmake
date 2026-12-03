# Shared by the just plug-ins: edit justAudio/shared/cmake/SuiteSetup.cmake, then run python3 shared/sync.py.
# Shared suite toolchain policy and pinned JUCE dependency.
if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()
if(MSVC)
    add_compile_options(/utf-8) # sources are UTF-8 (the UI's symbols); MSVC otherwise reads them as the system code page
endif()

# Link the Visual C++ runtime in, so a fresh Windows needs no Redistributable (as in justStem).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Export only the plug-in entry points (JUCE marks them explicitly). Without this the binary exports thousands
# of JUCE symbols, and in a JUCE-based host (or next to other JUCE plug-ins) dyld can bind them to the other
# copy of JUCE and crash.
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_OBJC_VISIBILITY_PRESET hidden)
set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target architecture")
endif()

include(FetchContent)
# JUCE 8.0.15 (pinned SHA-256, matching sibling project justStem).
FetchContent_Declare(JUCE
    URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.15.tar.gz
    URL_HASH SHA256=0eafd736286c6e7bb6958d79fce18d42cb654b8e231890d327b7cece379bd156
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(JUCE)

