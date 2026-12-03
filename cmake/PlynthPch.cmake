# Precompiled headers for the big targets. The headers hold only large, rarely changing third party and
# standard library includes. None of Plynth's own headers go in, since they change often.
option(PLYNTH_PRECOMPILED_HEADERS "Use precompiled headers for the core, cli, app and test programs" ON)

# Adds one of the headers in cmake/pch to a target, for C++ files only.
function(plynth_use_pch target header)
    if(NOT PLYNTH_PRECOMPILED_HEADERS)
        return()
    endif()
    target_precompile_headers(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:${PROJECT_SOURCE_DIR}/cmake/pch/${header}>")
endfunction()
