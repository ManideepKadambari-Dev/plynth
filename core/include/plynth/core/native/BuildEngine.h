#pragma once

#include <optional>
#include <string_view>

namespace plynth {

// 0.7.0. The engine that turns the build plan into meshes and writes the export files. Native is the default; Blender
// stays selectable and is the only engine that builds a .blend file.
// Machine setting "build_engine" (Settings.h), "--engine blender|native" on plynth build, export and link send.
enum class BuildEngine { Blender, Native };

inline constexpr BuildEngine kDefaultBuildEngine = BuildEngine::Native;

// "blender" or "native".
std::string_view buildEngineName(BuildEngine engine);

// The engine with that name. Empty for any other text.
std::optional<BuildEngine> buildEngineFromName(std::string_view name);

// The name the app shows: "Blender" or "Native".
std::string_view buildEngineLabel(BuildEngine engine);

}
