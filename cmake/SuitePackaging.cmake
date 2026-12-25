# Shared by the just plug-ins: edit justAudio/shared/cmake/SuitePackaging.cmake, then run python3 shared/sync.py.
# What happens to a plug-in once it's linked: third-party notices go in, macOS signs it (ad hoc), and it's installed
# where DAWs look. Done here rather than with JUCE's COPY_PLUGIN_AFTER_BUILD, which installs before the added files
# are in and the bundle is signed again.
option(JUSTSTEM_INSTALL_PLUGINS "Install built plug-ins into the user's plug-in folders after building" ON)

# Ships a third-party notice inside every plug-in: juststem_license(<file> <its name in the bundle>)
function(juststem_license file name)
    set_property(GLOBAL APPEND PROPERTY JUSTSTEM_LICENSES "${file}" "${name}")
endfunction()
juststem_license("${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" justStem-LICENSE.txt)
juststem_license("${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL-LICENSE.txt" Inter-LICENSE.txt)
juststem_license("${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/PHOSPHOR-LICENSE.txt" Phosphor-Icons-LICENSE.txt)

# JUCE, and the libraries compiled in with it.
juststem_license("${JUCE_SOURCE_DIR}/LICENSE.md" JUCE/LICENSE.md)
set(juce_modules "${JUCE_SOURCE_DIR}/modules")
juststem_license("${juce_modules}/juce_core/zip/zlib/README" JUCE/zlib-README.txt)
juststem_license("${juce_modules}/juce_graphics/fonts/harfbuzz/COPYING" JUCE/HarfBuzz-COPYING.txt)
juststem_license("${juce_modules}/juce_graphics/unicode/sheenbidi/LICENSE" JUCE/SheenBidi-LICENSE.txt)
juststem_license("${juce_modules}/juce_graphics/image_formats/jpglib/README" JUCE/libjpeg-README.txt)
juststem_license("${juce_modules}/juce_graphics/image_formats/pnglib/LICENSE" JUCE/libpng-LICENSE.txt)
juststem_license("${juce_modules}/juce_audio_formats/codecs/flac/Flac Licence.txt" JUCE/FLAC-LICENSE.txt)
juststem_license("${juce_modules}/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt" JUCE/Ogg-Vorbis-LICENSE.txt)
juststem_license("${juce_modules}/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt" JUCE/VST3-SDK-LICENSE.txt)
if(APPLE)
    juststem_license("${juce_modules}/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt" JUCE/AudioUnitSDK-LICENSE.txt)
endif()

# The folder a plug-in's data files go in: the bundle's Contents/Resources, or next to a plain executable.
function(juststem_resources_dir target result)
    get_target_property(kind ${target} JUCE_TARGET_KIND_STRING)
    if(APPLE)
        set(${result} "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Resources" PARENT_SCOPE)
    elseif(kind STREQUAL "VST3") # <name>.vst3/Contents/<architecture>/<binary>
        set(${result} "$<TARGET_FILE_DIR:${target}>/../Resources" PARENT_SCOPE)
    else()
        set(${result} "$<TARGET_FILE_DIR:${target}>" PARENT_SCOPE)
    endif()
endfunction()

function(juststem_package target)
    get_target_property(kind ${target} JUCE_TARGET_KIND_STRING)
    juststem_resources_dir(${target} resources)

    get_property(licenses GLOBAL PROPERTY JUSTSTEM_LICENSES)
    set(copies "")
    while(licenses)
        list(POP_FRONT licenses file name)
        list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "${file}" "${resources}/${name}")
    endwhile()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${resources}"
        ${copies}
        VERBATIM)

    if(APPLE)
        set(bundle "$<TARGET_BUNDLE_DIR:${target}>")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND codesign --force --sign - "${bundle}"
            VERBATIM)
    else()
        set(bundle "$<TARGET_FILE_DIR:${target}>/../..")
    endif()

    # For the current user only. Windows' VST3 folder (Program Files\Common Files\VST3) needs admin rights, so there
    # the bundle is left in the build folder to copy by hand.
    if(NOT JUSTSTEM_INSTALL_PLUGINS OR WIN32 OR "$ENV{HOME}" STREQUAL "")
        return()
    endif()
    if(kind STREQUAL "AU")
        set(installed "$ENV{HOME}/Library/Audio/Plug-Ins/Components/justStem.component")
    elseif(kind STREQUAL "VST3" AND APPLE)
        set(installed "$ENV{HOME}/Library/Audio/Plug-Ins/VST3/justStem.vst3")
    elseif(kind STREQUAL "VST3")
        set(installed "$ENV{HOME}/.vst3/justStem.vst3")
    else()
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${installed}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${bundle}" "${installed}"
        VERBATIM)
endfunction()
