# Use FLAC 1.5 for JUCE's reader and the multithreaded stem writer.
function(juststem_add_flac)
    foreach(option IN ITEMS BUILD_CXXLIBS BUILD_PROGRAMS BUILD_EXAMPLES BUILD_TESTING BUILD_DOCS
            INSTALL_MANPAGES INSTALL_PKGCONFIG_MODULES INSTALL_CMAKE_CONFIG_MODULE WITH_OGG BUILD_SHARED_LIBS)
        set(${option} OFF)
    endforeach()
    FetchContent_Declare(flac
        URL https://codeload.github.com/xiph/flac/tar.gz/refs/tags/1.5.0
        URL_HASH SHA256=aea54ed186ad07a34750399cb27fc216a2b62d0ffcd6dc2e3064a3518c3146f8
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(flac)
    target_compile_definitions(FLAC INTERFACE JUCE_INCLUDE_FLAC_CODE=0)
    set(JUSTSTEM_FLAC_LICENSE "${flac_SOURCE_DIR}/COPYING.Xiph" PARENT_SCOPE)
endfunction()
juststem_add_flac()
