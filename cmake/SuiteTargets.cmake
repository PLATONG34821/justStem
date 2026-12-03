# Shared by the just plug-ins: edit justAudio/shared/cmake/SuiteTargets.cmake, then run python3 shared/sync.py.
# Shared suite font resources and JUCE target configuration.
FetchContent_Declare(neargye-semver
    URL https://codeload.github.com/Neargye/semver/tar.gz/refs/tags/v1.0.1
    URL_HASH SHA256=3fc9c17e993e1dc1c5de95a253c632807d4c2b1cf4862b61aa9a55680ed15ac1
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(neargye-semver)

function(juststem_add_fonts target)
    juce_add_binary_data(${target} SOURCES
        resources/fonts/Inter-ExtraLight.ttf resources/fonts/Inter-Light.ttf
        resources/fonts/Inter-Regular.ttf resources/fonts/Inter-SemiBold.ttf)
endfunction()
function(juststem_juce_settings target scope)
    target_compile_definitions(${target} ${scope} JUCE_WEB_BROWSER=0 JUSTSTEM_VERSION="${PROJECT_VERSION}")
    target_include_directories(${target} SYSTEM PRIVATE "${neargye-semver_SOURCE_DIR}/include")
    target_link_libraries(${target} PRIVATE juststem_core ${JUSTSTEM_EXTRA_LIBRARIES} ${ARGN})
    if(JUSTSTEM_ENABLE_MP3)
        target_compile_definitions(${target} ${scope} JUCE_USE_MP3AUDIOFORMAT=1)
    endif()
endfunction()
