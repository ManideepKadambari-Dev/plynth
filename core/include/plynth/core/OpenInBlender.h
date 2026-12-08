#pragma once

#include "Settings.h"
#include "Status.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Opening the last build in Blender: the Build window's "Open in Blender", the Build menu's "Open last build in
// Blender" and "plynth build open". Blender starts in a normal window with the user's own Blender settings, on
// build/building.blend, and Plynth does not wait for it.

// Starts a program on its own, in a normal window, and does not wait. Nothing ties it to Plynth: it keeps running
// when Plynth ends. BlenderFailed with the system's reason when it does not start.
using DetachedStart = std::function<Status(const std::filesystem::path& program, const std::vector<std::wstring>& arguments)>;

// The Windows way of DetachedStart.
Status startDetached(const std::filesystem::path& program, const std::vector<std::wstring>& arguments);

struct OpenBuildResult {
    // NotFound "There is no build yet. Build the project first." when build/building.blend is not there;
    // NotAProject when the folder holds no project; the errors of chooseBlender when no usable Blender is found;
    // what start returns.
    Status status;
    std::filesystem::path blendFile; // absolute
    std::filesystem::path blender;   // the blender.exe used, absolute
    bool started = false;            // false for a dry run
};

// Opens build/building.blend of a project in the Blender the settings choose (chooseBlender with blender when
// given, as the app's button does). With dryRun nothing starts; the answer says what would. start empty:
// startDetached.
OpenBuildResult openBuildInBlender(const std::filesystem::path& projectFolder, const MachineSettings& settings,
                                   const std::optional<std::filesystem::path>& blender = std::nullopt,
                                   bool dryRun = false, const DetachedStart& start = {});

// Forgets the Blender the last Open in Blender picked, so the next one checks again. The setup check and a save of
// the settings call it.
void forgetBlenderChoice();

}
