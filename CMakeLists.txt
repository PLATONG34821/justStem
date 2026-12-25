cmake_minimum_required(VERSION 3.28)
set(SUITE_MACOS_MINIMUM 14.0) # Microsoft's ONNX Runtime doesn't load on older ones (cmake/OnnxRuntime.cmake)
include(cmake/SuitePlatform.cmake)
project(justStem VERSION 0.1.0 LANGUAGES ${SUITE_LANGUAGES})

include(cmake/SuiteSetup.cmake)
include(cmake/SuitePackaging.cmake)
include(cmake/SuiteTargets.cmake)
include(cmake/SuiteCli.cmake)
include(cmake/OnnxRuntime.cmake)
include(cmake/Packaging.cmake)
include(cmake/FFmpeg.cmake)

# libebur128's upstream CMake predates modern CMake. Build its single C source
# directly to keep the dependency static and inherit the suite's compiler settings.
FetchContent_Declare(libebur128
    URL https://codeload.github.com/jiixyj/libebur128/tar.gz/refs/tags/v1.2.6
    URL_HASH SHA256=baa7fc293a3d4651e244d8022ad03ab797ca3c2ad8442c43199afe8059faa613
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(libebur128)
juststem_license("${libebur128_SOURCE_DIR}/COPYING" libebur128-LICENSE.txt)
add_library(juststem_ebur128 STATIC "${libebur128_SOURCE_DIR}/ebur128/ebur128.c")
target_include_directories(juststem_ebur128 SYSTEM PUBLIC "${libebur128_SOURCE_DIR}/ebur128")
if(WIN32)
    target_include_directories(juststem_ebur128 SYSTEM PRIVATE "${libebur128_SOURCE_DIR}/ebur128/queue")
    juststem_license("${libebur128_SOURCE_DIR}/doc/license/queue.txt" libebur128-queue-LICENSE.txt)
endif()
if(MSVC)
    target_compile_definitions(juststem_ebur128 PRIVATE _USE_MATH_DEFINES)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(juststem_ebur128 PRIVATE m)
endif()

# r8brain: high-quality sample-rate conversion, compiled into the plug-in.
FetchContent_Declare(r8brain
    URL https://codeload.github.com/avaneev/r8brain-free-src/tar.gz/refs/tags/version-6.5
    URL_HASH SHA256=09114b9e6dc6ccee3049534bbb94a7d40a8a07fdfe86e4edce03f76078cee45d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(r8brain)
juststem_license("${r8brain_SOURCE_DIR}/LICENSE" r8brain-LICENSE.txt)

# Signalsmith Stretch (MIT): pitch shifting for Transpose. Header-only; Linear (MIT) is its FFT layer.
FetchContent_Declare(signalsmith-linear
    URL https://github.com/Signalsmith-Audio/linear/archive/refs/tags/0.6.4.tar.gz
    URL_HASH SHA256=2cb10d84b96c626255ab46c4aa4c80f64ae532be487063cff6a08903c1445a56
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)
FetchContent_Declare(signalsmith-stretch
    URL https://github.com/Signalsmith-Audio/signalsmith-stretch/archive/refs/tags/1.4.0.tar.gz
    URL_HASH SHA256=077235709ecf2a358545e3ca7bdf32859f70f5c9afb4493e078bd753c9aff284
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)
juststem_license("${signalsmith-linear_SOURCE_DIR}/LICENSE.txt" Signalsmith-Linear-LICENSE.txt)
juststem_license("${signalsmith-stretch_SOURCE_DIR}/LICENSE.txt" Signalsmith-Stretch-LICENSE.txt)

# ---------------------------------------------------------------- core: separation + analysis (no JUCE)
add_library(juststem_core STATIC
    src/core/Separator.cpp
    src/core/Analysis.cpp
    src/core/Chords.cpp
    src/core/Dsp.cpp
    src/core/OrtRuntime.cpp
    src/core/PitchShift.cpp
    src/core/Resampler.cpp
    src/core/Transcriber.cpp
    ${r8brain_SOURCE_DIR}/r8bbase.cpp)
target_include_directories(juststem_core PUBLIC src/core)
target_include_directories(juststem_core SYSTEM PRIVATE ${r8brain_SOURCE_DIR})
target_link_libraries(juststem_core PUBLIC onnxruntime::onnxruntime PRIVATE juststem_ebur128 signalsmith-stretch signalsmith-linear)
if(WIN32)
    target_link_libraries(juststem_core PRIVATE version) # GetFileVersionInfoW: the loaded msvcp140.dll's version
endif()
if(APPLE)
    target_sources(juststem_core PRIVATE src/core/CoreMLNet.mm) # MIDI on the Neural Engine / GPU
    set_source_files_properties(src/core/CoreMLNet.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(juststem_core PUBLIC "-framework CoreML" "-framework Foundation")
endif()
juststem_warnings(juststem_core)
if(MSVC)
    target_compile_options(juststem_core PRIVATE /bigobj) # Signalsmith's templates
endif()

# ---------------------------------------------------------------- JUCE layer
# reproc runs yt-dlp. Pinned to the upstream descriptor-enumeration fix for hosts with large descriptor limits.
FetchContent_Declare(reproc
    URL https://codeload.github.com/DaanDeMeyer/reproc/tar.gz/a0baaebaed47f0479ced6e906ce05ee910da9d66
    URL_HASH SHA256=ffcfac6325518e50d89b6abc275b321c38b7febccfc21310cc32dfd1d9485c66
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(reproc)
juststem_license("${reproc_SOURCE_DIR}/LICENSE" reproc-LICENSE.txt)
include(cmake/Archive.cmake)
include(cmake/Flac.cmake)
set(JUSTSTEM_EXTRA_LIBRARIES juce::juce_cryptography juststem_ffmpeg reproc archive_static FLAC::FLAC) # for src/io

set(JUSTSTEM_IO_SOURCES
    src/io/AudioFiles.cpp
    src/io/M4aDecoder.cpp
    src/io/Storage.cpp
    src/io/ToolInstaller.cpp
    src/io/UpdateCheck.cpp
    src/io/YouTube.cpp)

set(JUSTSTEM_PLUGIN_SOURCES
    ${JUSTSTEM_IO_SOURCES}
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/plugin/SongJob.cpp
    src/plugin/SongResult.cpp
    src/plugin/StemPlayer.cpp
    src/plugin/TransposedFiles.cpp
    src/plugin/ui/ChordView.cpp
    src/plugin/ui/Gauge.cpp
    src/plugin/ui/PlayerBar.cpp
    src/plugin/ui/SaveStems.cpp
    src/plugin/ui/SongTitle.cpp
    src/plugin/ui/StoragePanel.cpp
    src/plugin/ui/ThemeCore.cpp
    src/plugin/ui/ThemeButtons.cpp
    src/plugin/ui/Theme.cpp
    src/plugin/ui/UpdatePopup.cpp
    src/plugin/ui/Widgets.cpp)

# ---------------------------------------------------------------- the plug-in
juststem_add_plugin(
    CODE Ctst # predates the J<letter>NN scheme (CONVENTIONS.md); kept, or saved sessions lose the plug-in
    AU_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Tools
    FORMATS Standalone
    SOURCES ${JUSTSTEM_PLUGIN_SOURCES}
    MODULES juce::juce_audio_utils)

# ---------------------------------------------------------------- developer tools (not shipped)
# juststem_cli: separate / analyse / import from the command line, plus self-tests.
juce_add_console_app(juststem_cli PRODUCT_NAME "juststem_cli" NEEDS_CURL TRUE) # `import` downloads too
target_sources(juststem_cli PRIVATE tools/cli.cpp tools/selftest.cpp ${JUSTSTEM_IO_SOURCES})
juststem_juce_settings(juststem_cli PRIVATE juce::juce_audio_formats) # no UI, so no GUI modules
target_link_libraries(juststem_cli PRIVATE juce::juce_recommended_config_flags CLI11::CLI11)
juststem_copy_runtime(juststem_cli)

juststem_add_uitest(SOURCES ${JUSTSTEM_PLUGIN_SOURCES} MODULES juce::juce_audio_utils)
juststem_copy_runtime(juststem_uitest)

juststem_add_host_test(juststem_host_test AU_ID aufx,Ctst,Cvtl SOURCES tools/host_test.cpp)
