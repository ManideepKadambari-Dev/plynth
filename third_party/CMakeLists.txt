# Vendored libraries. Each is a static library built from the files committed here, with its own license file.
enable_language(C)

add_library(plynth_xatlas STATIC xatlas/xatlas.cpp)
add_library(plynth::xatlas ALIAS plynth_xatlas)
target_include_directories(plynth_xatlas PUBLIC xatlas)
target_compile_features(plynth_xatlas PUBLIC cxx_std_20)
target_compile_definitions(plynth_xatlas PRIVATE _CRT_SECURE_NO_WARNINGS)
set_property(TARGET plynth_xatlas PROPERTY COMPILE_OPTIONS $<$<CXX_COMPILER_ID:MSVC>:/W0> $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
set_property(TARGET plynth_xatlas PROPERTY FOLDER third_party)

add_library(plynth_ufbx STATIC ufbx/ufbx.c)
add_library(plynth::ufbx ALIAS plynth_ufbx)
target_include_directories(plynth_ufbx PUBLIC ufbx)
target_compile_definitions(plynth_ufbx PRIVATE _CRT_SECURE_NO_WARNINGS)
set_property(TARGET plynth_ufbx PROPERTY COMPILE_OPTIONS $<$<C_COMPILER_ID:MSVC>:/W0> $<$<C_COMPILER_ID:MSVC>:/utf-8>)
set_property(TARGET plynth_ufbx PROPERTY FOLDER third_party)
