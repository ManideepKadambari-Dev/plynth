# The headless Unreal Engine link test. It starts a real Unreal Editor and a real Blender, so it is added only
# when PLYNTH_UNREAL_TESTS is on, and never on GitHub. Its name starts with unreal_ so the GitHub test step can
# leave it out by name: the core tests tagged [unreal] carry the unreal label too and must still run there.
set(PLYNTH_UNREAL_EDITOR "C:/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealEditor.exe"
    CACHE FILEPATH "UnrealEditor.exe used by the headless Unreal test")

# Plain Python tests of the module's tables and graph code. They use a stand-in for the engine's python module,
# so they run anywhere with Python, and their name does not start with unreal_.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME engine_unreal_python
        COMMAND "${Python3_EXECUTABLE}" -I -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/python"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/python")
    set_tests_properties(engine_unreal_python PROPERTIES LABELS engine)
endif()

if(NOT PLYNTH_UNREAL_TESTS)
    return()
endif()

if(DEFINED ENV{GITHUB_ACTIONS})
    message(STATUS "The headless Unreal test is never added on GitHub")
    return()
endif()

if(NOT EXISTS "${PLYNTH_UNREAL_EDITOR}")
    message(WARNING "PLYNTH_UNREAL_TESTS is on but ${PLYNTH_UNREAL_EDITOR} does not exist, so the Unreal test is not added")
    return()
endif()

if(NOT TARGET plynth_launcher)
    message(WARNING "The headless Unreal test needs plynth.com, which this build does not make")
    return()
endif()

find_program(PLYNTH_WINDOWS_POWERSHELL NAMES powershell.exe REQUIRED)
message(STATUS "The headless Unreal test uses ${PLYNTH_UNREAL_EDITOR}")

add_test(NAME unreal_headless
    COMMAND "${PLYNTH_WINDOWS_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/run-headless.ps1"
            -Build "${CMAKE_BINARY_DIR}" -Config "$<CONFIG>"
            -Plynth "$<TARGET_FILE:plynth_launcher>" -Editor "${PLYNTH_UNREAL_EDITOR}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# One editor at a time, and the first start compiles shaders for a long while.
set_tests_properties(unreal_headless PROPERTIES LABELS unreal TIMEOUT 14400 RUN_SERIAL TRUE)
