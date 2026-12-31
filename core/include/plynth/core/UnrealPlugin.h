#pragma once

#include "Status.h"
#include "UnrealConnection.h"

#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// The PlynthLink plugin and a project (engines/unreal/plynth_unreal/plugin_install.py does the same in Python, and the
// two write the same marker). installUnrealPlugin copies the plugin sources into <project>/Plugins/PlynthLink and
// switches it on in the project file, unless the copy there is already the one Plynth ships. Prebuilt binaries for the
// engine's minor version (PlynthLink/Prebuilt/<minor>) go along when Plynth ships them. The editor loads a plugin only
// when it starts, so an editor that is open when the plugin is installed needs a restart. A send never installs it:
// the user does, from the export window or with "plynth link unreal plugin install".
// Install also switches on Unreal's Python plugin in the project file, which the plugin runs the send's steps with, so
// clicking Install is all a user does.
struct UnrealPluginResult {
    Status status;
    bool installed = false;                  // anything changed; false: it was already current
    bool copied = false;                     // the plugin files were copied
    std::vector<std::string> enabledPlugins; // the plugins it switched on in the project file
};

// What a send says when the plugin is not ready. The Python side (link_bundle.py) uses the same sentences.
inline constexpr std::string_view kUnrealPluginNotInstalled =
    "Plynth Link is not installed in this Unreal project. Install it from the export window or with plynth link unreal "
    "plugin install, then restart Unreal.";
inline constexpr std::string_view kUnrealPluginOld =
    "The Plynth Link in this Unreal project is older than this Plynth. Update it from the export window or with plynth "
    "link unreal plugin install, then restart Unreal.";
inline constexpr std::string_view kUnrealClosed =
    "Unreal closed before the building was sent. Open your project in Unreal again, then send again. What Plynth prepared is kept.";
inline constexpr std::string_view kUnrealPluginNotLoaded = "Plynth Link is installed but not loaded yet. Restart Unreal, then send again.";
inline constexpr std::string_view kUnrealPluginOldLoaded =
    "Unreal has an older Plynth Link loaded. Restart Unreal to load the new one, then send again.";

// The plugin in one Unreal project, as the files on disk show it.
struct UnrealPluginState {
    Status status;                   // NotFound when Plynth's own plugin or the project file is missing
    std::filesystem::path uproject;  // the project file
    std::string engineVersion;       // the version given, else the project's engine association, such as "5.9"
    bool present = false;            // Plugins/PlynthLink holds the plugin
    bool enabled = false;            // the project file switches it on
    bool python = false;             // the project file switches on Unreal's Python plugin
    bool current = false;            // the copy is the one this Plynth ships
    bool prebuilt = false;           // Plynth ships a prebuilt plugin for this engine version
    std::string installedVersion;    // the copy's version name, empty when there is none
    std::string shippedVersion;      // the version name of the plugin this Plynth ships
};

// "installed" when present, current and switched on with Python; "old" when present but not current; "off" when
// current but the plugin or Python is off; "missing" when there is no copy.
std::string_view unrealPluginStateName(const UnrealPluginState& state);

// Reads the plugin's state in a project. engineVersion empty reads the project's engine association.
UnrealPluginState unrealPluginState(const std::filesystem::path& projectFolder, std::string_view engineVersion = {},
                                    const std::filesystem::path& source = {});

// projectFolder is the folder with the .uproject file, or the project file itself; engineVersion is for example
// "5.9.0", empty reads the project's engine association. source is the PlynthLink folder; empty finds it beside the
// Unreal scripts (unrealScriptsFolder).
UnrealPluginResult installUnrealPlugin(const std::filesystem::path& projectFolder, std::string_view engineVersion,
                                       const std::filesystem::path& source = {});

// An Unreal project's plugin, and what the editor open with that project says about it.
struct UnrealPluginCheck {
    UnrealPluginState state;
    std::optional<UnrealEditorNode> editor; // the open editor with this project, when there is one
    std::optional<bool> loaded;             // that editor has the plugin loaded with this protocol; nothing without an editor
};

// Reads the plugin's state in a project and, when one of editors has the project open, whether it loaded the plugin
// (an editor of findUnrealEditors carries the session of a loaded plugin). The engine version comes from that editor,
// else from the project file.
UnrealPluginCheck checkUnrealPlugin(const std::filesystem::path& projectFolder, const std::vector<UnrealEditorNode>& editors);

// The project folder of an Unreal project path: the folder itself, or the folder of a .uproject file.
std::filesystem::path unrealProjectFolder(const std::filesystem::path& path);

// True when both name the same folder, whatever the slashes, case or final slash.
bool sameUnrealFolder(const std::filesystem::path& a, const std::filesystem::path& b);

// Which Unreal project the plugin's install and state work on, with no picking when it is clear: the one named, else
// the open editor's project that the building was sent to last (linked), else the only open editor's project, else the
// linked project even when Unreal is closed. NotFound when none is open or known, InvalidValue when several are open
// and none is the linked one; the message names them.
struct UnrealProjectChoice {
    Status status;
    std::filesystem::path folder;
};
UnrealProjectChoice chooseUnrealProject(const std::filesystem::path& named, const std::filesystem::path& linked,
                                        const std::vector<UnrealEditorNode>& open);

// Checks before a send that the editor can take it: the plugin is in its project, current and switched on with Python,
// and the editor has it loaded with this protocol. EnginePluginMissing with one of the sentences above when not.
Status checkUnrealPluginReady(const UnrealEditorNode& editor);

}
