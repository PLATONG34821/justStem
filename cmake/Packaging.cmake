# What justStem's plug-ins ship besides the binary: ONNX Runtime, where OrtRuntime.cpp finds it, and optionally the
# models, where justStemProcessor::defaultModelFile finds them.
#
#   macOS bundles  Contents/Frameworks/<runtime>, Contents/Resources/<models>
#   VST3 bundles   Contents/<arch>/<runtime> next to the binary, Contents/Resources/<models>
#   Standalone     <runtime> and <models> next to the executable

set(JUSTSTEM_BUNDLE_MODELS "FAST" CACHE STRING "Models to bundle inside plug-in packages: FAST, ALL, or OFF")
set_property(CACHE JUSTSTEM_BUNDLE_MODELS PROPERTY STRINGS FAST ALL OFF)
set(JUSTSTEM_MODELS "")
set(JUSTSTEM_MIDI_COREML_DIR "")
if(JUSTSTEM_BUNDLE_MODELS AND NOT JUSTSTEM_BUNDLE_MODELS STREQUAL "OFF")
    # FAST: the fast model.
    set(JUSTSTEM_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/models/htdemucs_6s_opt.onnx")
    if(NOT EXISTS "${JUSTSTEM_MODEL}")
        message(FATAL_ERROR "Missing ${JUSTSTEM_MODEL}.\n"
            "Build it with scripts/prepare_demucs_onnx.py (see the comment at the top of that script).")
    endif()
    set(JUSTSTEM_MODELS "${JUSTSTEM_MODEL}")
    if(JUSTSTEM_BUNDLE_MODELS STREQUAL "ALL")
        # ALL: also the HQ model and the MIDI model, when they've been built / fetched.
        set(JUSTSTEM_HQ_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/models/bs_roformer_sw_6stem_opt.onnx")
        if(EXISTS "${JUSTSTEM_HQ_MODEL}")
            list(APPEND JUSTSTEM_MODELS "${JUSTSTEM_HQ_MODEL}")
            message(STATUS "Bundling the HQ model: ${JUSTSTEM_HQ_MODEL}")
        else()
            message(STATUS "No HQ model (${JUSTSTEM_HQ_MODEL}); building without bundled HQ model. See scripts/prepare_roformer_onnx.py.")
        endif()
        set(JUSTSTEM_MIDI_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/models/transkun_piano.onnx")
        set(JUSTSTEM_MIDI_HEADS "${CMAKE_CURRENT_SOURCE_DIR}/models/transkun_piano_heads.onnx")
        set(JUSTSTEM_MIDI_FRONTEND "${CMAKE_CURRENT_SOURCE_DIR}/models/transkun_piano_frontend.bin")
        if(EXISTS "${JUSTSTEM_MIDI_MODEL}" AND EXISTS "${JUSTSTEM_MIDI_HEADS}" AND EXISTS "${JUSTSTEM_MIDI_FRONTEND}")
            list(APPEND JUSTSTEM_MODELS "${JUSTSTEM_MIDI_MODEL}" "${JUSTSTEM_MIDI_HEADS}" "${JUSTSTEM_MIDI_FRONTEND}")
            message(STATUS "Bundling the MIDI model")
            if(APPLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/models/transkun_piano.mlpackage")
                set(JUSTSTEM_MIDI_COREML_DIR "${CMAKE_CURRENT_SOURCE_DIR}/models/transkun_piano.mlpackage")
                message(STATUS "Bundling the MIDI Core ML model: ${JUSTSTEM_MIDI_COREML_DIR}")
            endif()
        else()
            message(STATUS "No MIDI model (need all three transkun_piano files); building without it bundled. See scripts/fetch_model.sh midi.")
        endif()
    endif()
endif()

# Copy ONNX Runtime next to a developer tool so it runs from the build folder.
function(juststem_copy_runtime target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_RUNTIME_FILES} "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
    if(UNIX)
        set_target_properties(${target} PROPERTIES BUILD_RPATH "${ORT_LIB_DIR}")
    endif()
endfunction()

# Called by juststem_add_plugin for each format, before it's signed.
function(juststem_add_bundle_files target)
    juststem_resources_dir(${target} resources)
    if(JUSTSTEM_MODELS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${resources}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${JUSTSTEM_MODELS} "${resources}/"
            VERBATIM)
    endif()
    if(JUSTSTEM_MIDI_COREML_DIR)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${JUSTSTEM_MIDI_COREML_DIR}" "${resources}/transkun_piano.mlpackage"
            VERBATIM)
    endif()
    if(APPLE)
        set(frameworks "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${frameworks}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_RUNTIME_FILES} "${frameworks}/"
            # On CI, re-signing Microsoft's signed dylib prints "timestamps differ by 181 seconds" and the
            # chain stops there (touch did not help). Drop the existing signature first (unconfirmed; see CI).
            COMMAND codesign --remove-signature "${frameworks}/libonnxruntime.1.dylib"
            COMMAND codesign --force --sign - "${frameworks}/libonnxruntime.1.dylib"
            VERBATIM)
        set_target_properties(${target} PROPERTIES
            BUILD_RPATH "@loader_path/../Frameworks" INSTALL_RPATH "@loader_path/../Frameworks")
    else()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_RUNTIME_FILES} "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
        if(UNIX) # Linux: find the runtime next to the binary
            set_target_properties(${target} PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
        endif()
    endif()
endfunction()
