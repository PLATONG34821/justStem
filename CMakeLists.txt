cmake_minimum_required(VERSION 3.28)
if(CMAKE_HOST_APPLE)
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version" FORCE)
    endif()
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Build architecture on Apple" FORCE)
    endif()
endif()

# Objective-C is only needed on Apple (JUCE's macOS sources). Enabling it elsewhere makes CMake probe
# clang's Objective-C defaults, which fails with MSVC's bundled Clang ("CMAKE_OBJC_STANDARD_COMPUTED_DEFAULT
# should be set for Clang").
set(JUSTSTEM_LANGUAGES C CXX)
if(CMAKE_HOST_APPLE)
    list(APPEND JUSTSTEM_LANGUAGES OBJC OBJCXX)
endif()
project(justStem VERSION 0.1.0 LANGUAGES ${JUSTSTEM_LANGUAGES})

include(cmake/SuiteSetup.cmake)
include(cmake/SuiteTargets.cmake)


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
add_library(juststem_ebur128 STATIC "${libebur128_SOURCE_DIR}/ebur128/ebur128.c")
target_include_directories(juststem_ebur128 SYSTEM PUBLIC "${libebur128_SOURCE_DIR}/ebur128")
if(WIN32)
    target_include_directories(juststem_ebur128 SYSTEM PRIVATE "${libebur128_SOURCE_DIR}/ebur128/queue")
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
if(MSVC)
    target_compile_options(juststem_core PRIVATE /W4 /bigobj) # bigobj: Signalsmith templates
else()
    target_compile_options(juststem_core PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------- JUCE layer
set(JUSTSTEM_IO_SOURCES
    src/io/AudioFiles.cpp
    src/io/M4aDecoder.cpp
    src/io/Storage.cpp
    src/io/ToolInstaller.cpp
    src/io/UpdateCheck.cpp
    src/io/YouTube.cpp)

set(JUSTSTEM_PLUGIN_SOURCES
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/plugin/SongJob.cpp
    src/plugin/SongResult.cpp
    src/plugin/StemPlayer.cpp
    src/plugin/TransposedFiles.cpp
    src/plugin/ui/ChordView.cpp
    src/plugin/ui/PlayerBar.cpp
    src/plugin/ui/SaveStems.cpp
    src/plugin/ui/SongTitle.cpp
    src/plugin/ui/StoragePanel.cpp
    src/plugin/ui/ThemeCore.cpp
    src/plugin/ui/Theme.cpp
    src/plugin/ui/UpdatePopup.cpp
    src/plugin/ui/Widgets.cpp)

# Inter (SIL Open Font License), embedded so the UI looks the same on every OS.
juststem_add_fonts(juststem_fonts)

# Settings shared by every JUCE target. The plug-in needs them PUBLIC (JUCE's format wrappers
# must see the same configuration); the developer tools use PRIVATE. After `scope`: the JUCE modules
# the target needs besides juce_cryptography (the src/io layer's), e.g. juce::juce_audio_utils for a UI.
# Pin the upstream descriptor-enumeration fix for hosts with large descriptor limits.
FetchContent_Declare(reproc
    URL https://codeload.github.com/DaanDeMeyer/reproc/tar.gz/a0baaebaed47f0479ced6e906ce05ee910da9d66
    URL_HASH SHA256=ffcfac6325518e50d89b6abc275b321c38b7febccfc21310cc32dfd1d9485c66
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(reproc)
include(cmake/Archive.cmake)
include(cmake/Flac.cmake)
set(JUSTSTEM_EXTRA_LIBRARIES juce::juce_cryptography juststem_ffmpeg reproc archive_static FLAC::FLAC)


# ---------------------------------------------------------------- the plug-in
set(JUSTSTEM_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND JUSTSTEM_FORMATS AU)
endif()

juce_add_plugin(justStem
    COMPANY_NAME "just"               # the family's name in DAWs, shared across the just suite (IDs below unchanged)
    BUNDLE_ID "com.juststem.juststem"
    PLUGIN_MANUFACTURER_CODE Cvtl     # shared manufacturer code across the just family
    PLUGIN_CODE Ctst                  # predates the J<letter>NN scheme (CONVENTIONS.md); kept, or saved sessions lose the plug-in
    FORMATS ${JUSTSTEM_FORMATS}
    PRODUCT_NAME "justStem"
    IS_SYNTH FALSE
    NEEDS_CURL TRUE  # Linux: HTTPS (downloading yt-dlp and Deno) needs libcurl
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE  # juststem_package installs instead
    VST3_CATEGORIES Fx Tools
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(justStem PRIVATE ${JUSTSTEM_IO_SOURCES} ${JUSTSTEM_PLUGIN_SOURCES})
juststem_juce_settings(justStem PUBLIC juce::juce_audio_utils)
target_compile_definitions(justStem PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(justStem PRIVATE juststem_fonts)
target_link_libraries(justStem PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Install for the current user where DAWs look. Windows' VST3 folder (Program Files\Common Files\VST3)
# needs admin rights, so there the bundle is left in the build folder to copy by hand.
option(JUSTSTEM_INSTALL_PLUGINS "Install built plug-ins into the user's plug-in folders after building" ON)
set(juststem_install OFF)
if(JUSTSTEM_INSTALL_PLUGINS AND DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
    set(juststem_install ON)
endif()

if(APPLE AND juststem_install)
    juststem_package(justStem_VST3 INSTALL_DIR "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
    juststem_package(justStem_AU INSTALL_DIR "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
elseif(APPLE)
    juststem_package(justStem_VST3)
    juststem_package(justStem_AU)
elseif(WIN32 OR NOT juststem_install)
    juststem_package(justStem_VST3)
else()
    juststem_package(justStem_VST3 INSTALL_DIR "$ENV{HOME}/.vst3")
endif()
juststem_package(justStem_Standalone)

# ---------------------------------------------------------------- developer tools (not shipped)
# juststem_cli: separate / analyse / import from the command line, plus self-tests.
include(cmake/SuiteCli.cmake)
juce_add_console_app(juststem_cli PRODUCT_NAME "juststem_cli" NEEDS_CURL TRUE) # `import` downloads too
target_sources(juststem_cli PRIVATE tools/cli.cpp tools/selftest.cpp ${JUSTSTEM_IO_SOURCES})
juststem_juce_settings(juststem_cli PRIVATE juce::juce_audio_formats) # no UI, so no GUI modules
target_link_libraries(juststem_cli PRIVATE juce::juce_recommended_config_flags CLI11::CLI11)
juststem_copy_runtime(juststem_cli)

# juststem_uitest: runs the real plug-in code without a DAW (screenshots, audio, save/reload).
juce_add_console_app(juststem_uitest PRODUCT_NAME "juststem_uitest" NEEDS_CURL TRUE)
target_sources(juststem_uitest PRIVATE tools/uitest.cpp ${JUSTSTEM_IO_SOURCES} ${JUSTSTEM_PLUGIN_SOURCES})
juststem_juce_settings(juststem_uitest PRIVATE juce::juce_audio_utils)
target_compile_definitions(juststem_uitest PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="justStem" JucePlugin_Build_Standalone=0)
target_link_libraries(juststem_uitest PRIVATE juststem_fonts juce::juce_recommended_config_flags)
juststem_copy_runtime(juststem_uitest)

# juststem_host_test: DAW checks against the INSTALLED plug-ins (VST3 + AU) through JUCE's real plug-in hosting.
juce_add_console_app(juststem_host_test PRODUCT_NAME "juststem_host_test")
target_sources(juststem_host_test PRIVATE tools/host_test.cpp)
target_compile_definitions(juststem_host_test PRIVATE
    HOST_TEST_PLUGIN="justStem"
    HOST_TEST_AU_ID="AudioUnit:Effects/aufx,Ctst,Cvtl"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=$<BOOL:${APPLE}>)
target_link_libraries(juststem_host_test PRIVATE
    juce::juce_audio_processors
    juce::juce_gui_basics
    juce::juce_recommended_config_flags)
if(APPLE)
    target_link_libraries(juststem_host_test PRIVATE "-framework CoreAudioKit") # AU generic views
endif()
