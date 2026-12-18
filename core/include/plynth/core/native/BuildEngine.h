#pragma once

#include <optional>
#include <string_view>

namespace plynth {

// 0.7.0. The engine that turns the build plan into meshes and writes the export files. Blender is the default until
// the parity harness (native/Parity.h) passes for every part; Native is offered as "Native (preview)" until then.
// Machine setting "build_engine" (Settings.h), "--engine blender|native" on plynth build, export and link send.
enum class BuildEngine { Blender, Native };

inline constexpr BuildEngine kDefaultBuildEngine = BuildEngine::Blender;

// "blender" or "native".
std::string_view buildEngineName(BuildEngine engine);

// The engine with that name. Empty for any other text.
std::optional<BuildEngine> buildEngineFromName(std::string_view name);

// The name the app shows: "Blender" or "Native (preview)".
std::string_view buildEngineLabel(BuildEngine engine);

}
