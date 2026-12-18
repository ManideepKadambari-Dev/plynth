#include "../Common.h"

#include <plynth/core/Settings.h>
#include <plynth/core/SettingsChecks.h>

#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

struct SetOptions {
    std::string library;
    std::string projects;
    std::string blender;
    std::string keepZips;
    std::string updateCheck;
    std::string buildEngine;
    long long triangleWarning = 0;
    long long interfaceScale = 0;
    long long autosaveSeconds = 0;
    bool hasLibrary = false;
    bool hasProjects = false;
    bool hasBlender = false;
    bool hasKeepZips = false;
    bool hasUpdateCheck = false;
    bool hasBuildEngine = false;
    bool hasTriangleWarning = false;
    bool hasInterfaceScale = false;
    bool hasAutosaveSeconds = false;
};

// The settings as printed by settings show and settings set.
Answer settingsAnswer(const std::string& command, const MachineSettings& settings, bool exists) {
    Json shown = settingsToJson(settings);
    shown.erase("format");
    shown.erase("version");
    Json result = Json::object();
    result["file"] = pathToUtf8(settingsFile());
    result["exists"] = exists;
    result["settings"] = std::move(shown);
    return success(command, std::move(result));
}

// An absolute path for a folder or file typed by the user, relative to the current folder.
std::filesystem::path absolutePath(const RunContext& context, const std::string& text) {
    return (context.currentFolder / pathFromUtf8(text)).lexically_normal();
}

// Shows the settings file, or the defaults when there is none yet.
Answer settingsShow() {
    const std::string command = "settings show";
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    return settingsAnswer(command, loaded.settings, loaded.exists);
}

// Checks every requested change before anything is saved, then saves them together.
Answer settingsSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "settings set";
    if (!options.hasLibrary && !options.hasProjects && !options.hasBlender &&
        !options.hasKeepZips && !options.hasUpdateCheck && !options.hasBuildEngine && !options.hasTriangleWarning && !options.hasInterfaceScale &&
        !options.hasAutosaveSeconds) {
        return badArguments(command, "bad_arguments", "Give at least one option to change. Run 'plynth help'.");
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    MachineSettings settings = loaded.settings;

    if (options.hasLibrary) {
        if (options.library == "none") {
            settings.library.reset();
        } else {
            const std::filesystem::path folder = absolutePath(context, options.library);
            if (const Status checked = checkLibraryChoice(folder); !checked.ok()) {
                return failure(command, checked);
            }
            settings.library = folder;
        }
    }
    if (options.hasProjects) {
        if (options.projects == "none") {
            settings.projects.reset();
        } else {
            const std::filesystem::path folder = absolutePath(context, options.projects);
            if (const Status checked = checkProjectsChoice(folder); !checked.ok()) {
                return failure(command, checked);
            }
            settings.projects = folder;
        }
    }
    if (options.hasBlender) {
        if (options.blender == "none") {
            settings.blender.reset();
        } else {
            const std::filesystem::path file = absolutePath(context, options.blender);
            const BlenderPickCheck checked = checkBlenderChoice(file, stopToken(context));
            if (!checked.status.ok()) {
                return failure(command, checked.status);
            }
            settings.blender = file;
        }
    }
    if (options.hasKeepZips) {
        settings.keepImportedZips = options.keepZips == "true";
    }
    if (options.hasUpdateCheck) {
        settings.updateCheck = options.updateCheck == "true";
    }
    if (options.hasBuildEngine) {
        const std::optional<BuildEngine> engine = buildEngineFromName(options.buildEngine);
        if (!engine) {
            return badArguments(command, "bad_arguments", "--build-engine takes blender or native.");
        }
        settings.buildEngine = *engine;
    }
    if (options.hasTriangleWarning) {
        if (const Status checked = checkTriangleWarning(options.triangleWarning); !checked.ok()) {
            return failure(command, checked);
        }
        settings.triangleWarning = options.triangleWarning;
    }
    if (options.hasInterfaceScale) {
        if (const Status checked = checkInterfaceScale(options.interfaceScale); !checked.ok()) {
            return failure(command, checked);
        }
        settings.interfaceScale = static_cast<int>(options.interfaceScale);
    }
    if (options.hasAutosaveSeconds) {
        if (const Status checked = checkAutosaveSeconds(options.autosaveSeconds); !checked.ok()) {
            return failure(command, checked);
        }
        settings.autosaveSeconds = static_cast<int>(options.autosaveSeconds);
    }

    const Status saved = saveSettings(settings);
    if (!saved.ok()) {
        return failure(command, saved);
    }
    return settingsAnswer(command, settings, true);
}

}

std::vector<CommandSpec> settingsCommands() {
    CommandSpec show;
    show.words = {"settings", "show"};
    show.description = "Show the machine settings: library, projects folder, Blender, build engine, interface scale, autosave and import options.";
    show.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return settingsShow(); };
    };

    CommandSpec set;
    set.words = {"settings", "set"};
    set.description = "Change machine settings. Folders and Blender are checked before anything is saved.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        sub.add_option("--library", options->library, "Library folder, or none to clear it.")
            ->type_name("folder|none")
            ->each([options](const std::string&) { options->hasLibrary = true; });
        sub.add_option("--projects", options->projects, "Where new projects go, or none to clear it.")
            ->type_name("folder|none")
            ->each([options](const std::string&) { options->hasProjects = true; });
        sub.add_option("--blender", options->blender, "The blender.exe to use, or none for the newest found.")
            ->type_name("file|none")
            ->each([options](const std::string&) { options->hasBlender = true; });
        sub.add_option("--keep-zips", options->keepZips, "Keep a zip after its asset was imported.")
            ->type_name("true|false")
            ->check(CLI::IsMember({"true", "false"}))
            ->each([options](const std::string&) { options->hasKeepZips = true; });
        sub.add_option("--update-check", options->updateCheck, "Look for a newer Plynth when the app starts.")
            ->type_name("true|false")
            ->check(CLI::IsMember({"true", "false"}))
            ->each([options](const std::string&) { options->hasUpdateCheck = true; });
        sub.add_option("--build-engine", options->buildEngine,
                       "The engine that builds and exports when a command has no --engine: blender, or native "
                       "(preview, needs no Blender).")
            ->type_name("blender|native")
            ->each([options](const std::string&) { options->hasBuildEngine = true; });
        sub.add_option("--triangle-warning", options->triangleWarning,
                       "Imports with more triangles than this get a warning.")
            ->type_name("number")
            ->each([options](const std::string&) { options->hasTriangleWarning = true; });
        sub.add_option("--interface-scale", options->interfaceScale,
                       "Size of everything in the app in percent: 100, 125 or 150. Applies after a restart.")
            ->type_name("100|125|150")
            ->each([options](const std::string&) { options->hasInterfaceScale = true; });
        sub.add_option("--autosave-seconds", options->autosaveSeconds,
                       "How often the open project is autosaved, 10 to 600 seconds.")
            ->type_name("seconds")
            ->each([options](const std::string&) { options->hasAutosaveSeconds = true; });
        return [options](const RunContext& context) { return settingsSet(context, *options); };
    };

    return {show, set};
}

}
