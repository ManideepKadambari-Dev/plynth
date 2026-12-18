#pragma once

#include "Status.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace plynth {

// The PlynthLink plugin and a project (engines/unreal/plynth_unreal/plugin_install.py does the same in Python, and the
// two write the same marker). installUnrealPlugin copies the plugin sources into <project>/Plugins/PlynthLink and
// switches it on in the project file, unless the copy there is already the one Plynth ships. Prebuilt binaries for the
// engine's minor version (PlynthLink/Prebuilt/<minor>) go along when Plynth ships them. The editor loads a plugin only
// when it starts, so a send into a running editor that got the plugin now uses it from the next start.
struct UnrealPluginResult {
    Status status;
    bool installed = false; // files were copied or the plugin was switched on; false: it was already current
};

// projectFolder is the folder with the .uproject file, or the project file itself; engineVersion is for example
// "5.9.0". source is the PlynthLink folder; empty finds it beside the Unreal scripts (unrealScriptsFolder).
UnrealPluginResult installUnrealPlugin(const std::filesystem::path& projectFolder, std::string_view engineVersion,
                                       const std::filesystem::path& source = {});

}
