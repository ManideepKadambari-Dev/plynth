#include "plynth/core/native/BuildEngine.h"

namespace plynth {

// "blender" or "native".
std::string_view buildEngineName(BuildEngine engine)
{
    return engine == BuildEngine::Native ? "native" : "blender";
}

// The engine with that name.
std::optional<BuildEngine> buildEngineFromName(std::string_view name)
{
    if (name == "blender") return BuildEngine::Blender;
    if (name == "native") return BuildEngine::Native;
    return std::nullopt;
}

// The name the app shows.
std::string_view buildEngineLabel(BuildEngine engine)
{
    return engine == BuildEngine::Native ? "Native (preview)" : "Blender";
}

}
