#include "plynth/core/RecentProjects.h"

namespace plynth {

namespace fs = std::filesystem;

// Changes only the recent list of the settings file and writes it back when the change asks for it.
Status editRecentProjects(const fs::path& settingsFile, const std::function<bool(MachineSettings&)>& change,
                          std::vector<RecentProject>* recent)
{
    SettingsLoad load = loadSettings(settingsFile);
    if (!load.status.ok()) return load.status;

    const std::vector<RecentProject> before = load.settings.recentProjects;
    const bool write = change(load.settings);
    if (write) {
        const Status saved = saveSettings(load.settings, settingsFile);
        if (!saved.ok()) return saved;
    }
    if (recent) *recent = write ? load.settings.recentProjects : before;
    return {};
}

// Puts a project at the top of the recent list in the settings file.
Status noteRecentProject(const fs::path& settingsFile, const fs::path& projectFolder, const std::string& name,
                         SessionTime when)
{
    std::error_code ec;
    fs::path folder = fs::absolute(projectFolder, ec);
    if (ec) folder = projectFolder;
    return editRecentProjects(settingsFile, [&](MachineSettings& settings) {
        addRecentProject(settings, folder, name, when);
        return true;
    });
}

}
