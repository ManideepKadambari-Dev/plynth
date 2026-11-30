#pragma once

#include "EditSession.h"
#include "Settings.h"
#include "Status.h"

#include <filesystem>
#include <functional>
#include <string>

namespace plynth {

// Changing the recent projects list of the machine settings file from the app or the CLI, without touching
// anything else in that file (DESIGN.md section 7.19e: opening or saving a project adds it).

// Reads the settings file again, changes only its recent list with change, and writes it back when change returns
// true. A file that cannot be read is never written, so it is never replaced by defaults: the status of
// loadSettings then. A missing file is made with the defaults and the change. recent gets the list as written (or as
// read when nothing was written). The app's LibraryHost uses it too.
Status editRecentProjects(const std::filesystem::path& settingsFile,
                          const std::function<bool(MachineSettings&)>& change,
                          std::vector<RecentProject>* recent = nullptr);

// Puts a project at the top of the recent list of the settings file (addRecentProject with now). The CLI calls it
// after "project new", "project save", "samples open" and "samples add" have written a project, and after
// "session begin"; other commands do not, so a script does not write the settings file on every edit.
Status noteRecentProject(const std::filesystem::path& settingsFile, const std::filesystem::path& projectFolder,
                         const std::string& name, SessionTime when);

}
