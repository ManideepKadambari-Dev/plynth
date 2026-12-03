#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/NewProject.h>
#include <plynth/core/PlanImage.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/QualityTargets.h>
#include <plynth/core/RecentProjects.h>
#include <plynth/core/Settings.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/SettingsCommands.h>

#include <cmath>
#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

// Puts the project on the recent list of the settings file. A failure becomes a warning: the command's own work is done.
void noteRecent(Answer& answer, const std::filesystem::path& folder, const std::string& name) {
    const Status noted = noteRecentProject(settingsFile(), folder, name, sessionNow());
    if (!noted.ok()) {
        answer.warnings.push_back({std::string(errorCodeName(noted.code)), noted.message});
    }
}

struct NewOptions {
    std::string project;
    std::string image;
    std::string exportMode = "single";
    double grid = kDefaultGridSize;
    std::string name;
    bool noAgentGuide = false;
};

// Makes a new project in a new or empty folder, with the plan image copied in when one is given.
Answer projectNew(const RunContext& context, const NewOptions& options) {
    const std::string command = "project new";
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);

    if (const Status checked = checkNewProjectFolder(folder); !checked.ok()) {
        return failure(command, checked);
    }
    if (!std::isfinite(options.grid) || options.grid <= 0.0) {
        return failure(command, fail(ErrorCode::InvalidValue, "The grid size must be above zero."));
    }

    std::filesystem::path imagePath;
    if (!options.image.empty()) {
        imagePath = (context.currentFolder / pathFromUtf8(options.image)).lexically_normal();
        const PlanImageProbe probe = probePlanImage(imagePath);
        if (!probe.ok()) {
            return failure(command, fail(ErrorCode::ImageError, probe.message));
        }
    }

    Project project = makeNewProject();
    project.settings.name = options.name.empty() ? pathToUtf8(folder.filename()) : options.name;
    project.settings.exportMode = exportModeFromName(options.exportMode).value_or(ExportMode::Single);
    project.settings.gridSize = options.grid;

    Document document;
    document.replace(std::move(project), {});
    if (!imagePath.empty()) {
        const Status set = document.execute(std::make_unique<SetFloorImageCommand>(
            defaultFloorId(document.plan()), pathToUtf8(imagePath)));
        if (!set.ok()) {
            return failure(command, set);
        }
    }

    Project toSave = document.project();
    NewProjectOptions newOptions;
    newOptions.agentGuide = !options.noAgentGuide;
    const NewProjectResult made = createNewProject(toSave, folder, {}, newOptions);
    if (!made.status.ok()) {
        return failure(command, made.status);
    }
    Json result = projectInfoJson(folder, toSave);
    std::optional<AnswerWarning> warning;
    result["agent_guide"] = "skipped";
    if (newOptions.agentGuide) {
        const AgentFileWrite& guide = made.agentGuide;
        if (!guide.status.ok()) {
            warning = AnswerWarning{std::string(errorCodeName(guide.status.code)), guide.status.message};
        } else {
            result["agent_guide"] = guide.result == AgentFileResult::Written ? "written" : "kept";
        }
    }
    Answer answer = success(command, std::move(result));
    if (warning) {
        answer.warnings.push_back(*warning);
    }
    noteRecent(answer, folder, toSave.settings.name);
    return answer;
}

// Reports what a project folder holds.
Answer projectInfo(const RunContext& context, const std::string& projectOption) {
    const std::string command = "project info";
    const std::filesystem::path folder = resolveProjectFolder(context, projectOption);
    Answer refused;
    if (!checkLock(command, folder, true, refused)) {
        return refused;
    }
    const ProjectLoad loaded = loadProject(folder);
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    return success(command, projectInfoJson(folder, loaded.project));
}

// Saves the project in another folder, as File > Save as does. The project in the first folder stays as it is.
Answer projectSaveAs(const RunContext& context, const std::string& projectOption, const std::string& target) {
    const std::string command = "project save-as";
    const std::filesystem::path folder = resolveProjectFolder(context, projectOption);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const std::filesystem::path to = userPath(context, target);
    SaveReport report;
    if (const Status saved = document.saveAs(to, &report); !saved.ok()) {
        return failure(command, saved);
    }
    Answer answer = success(command, projectInfoJson(document.folder(), document.project()));
    addSaveWarnings(answer, report);
    noteRecent(answer, document.folder(), document.project().settings.name);
    return answer;
}

// Saves the autosave the app left behind as the project, or throws it away with --discard.
Answer projectRecover(const RunContext& context, const std::string& projectOption, bool discard) {
    const std::string command = "project recover";
    const std::filesystem::path folder = resolveProjectFolder(context, projectOption);
    Answer refused;
    if (!checkLock(command, folder, false, refused)) {
        return refused;
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    if (const Status done = recoverAutosave(folder, discard); !done.ok()) {
        return failure(command, done);
    }
    const ProjectLoad loaded = loadProject(folder);
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    Json result = projectInfoJson(folder, loaded.project);
    result["recovered"] = !discard;
    result["discarded"] = discard;
    Answer answer = success(command, std::move(result));
    addNewBackups(answer, folder, kept);
    return answer;
}

// One recent project as project recent prints it.
Json recentEntry(const RecentProject& recent) {
    std::error_code ignored;
    Json entry = Json::object();
    entry["path"] = pathToUtf8(recent.path);
    entry["name"] = recent.name;
    entry["last_opened"] = formatSessionTime(recent.lastOpened);
    entry["exists"] = std::filesystem::is_directory(recent.path, ignored);
    return entry;
}

// Lists the recent projects, newest first, or takes one off the list. Nothing but the settings file is touched.
Answer projectRecent(const RunContext& context, const std::string& removePath) {
    const std::string command = "project recent";
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    MachineSettings settings = loaded.settings;
    Json result = Json::object();
    if (!removePath.empty()) {
        const std::filesystem::path folder = userPath(context, removePath);
        if (!removeRecentProject(settings, folder)) {
            return failure(command, fail(ErrorCode::NotFound, "There is no recent project " + pathToUtf8(folder) + "."));
        }
        const Status saved = saveSettings(settings);
        if (!saved.ok()) {
            return failure(command, saved);
        }
        result["removed"] = pathToUtf8(folder);
    }
    Json projects = Json::array();
    for (const RecentProject& recent : settings.recentProjects) {
        projects.push_back(recentEntry(recent));
    }
    const std::size_t count = projects.size();
    result["projects"] = std::move(projects);
    result["count"] = count;
    return success(command, std::move(result));
}

struct SetOptions {
    std::string project;
    std::string exportMode;
    std::string qualityTarget;
    std::optional<double> grid;
    std::optional<double> doorWidth;
    std::optional<double> doorHeight;
    std::optional<double> windowWidth;
    std::optional<double> windowHeight;
    std::optional<double> windowSill;
    std::optional<double> newFloorHeight;
    std::optional<double> wallItemCentre;
};

// Changes the grid size and the default sizes in one step. Nothing changes when any value is refused.
Answer projectSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "project set";
    const bool anyDefault = options.doorWidth || options.doorHeight || options.windowWidth || options.windowHeight ||
                            options.windowSill || options.newFloorHeight || options.wallItemCentre;
    if (!options.grid && !anyDefault && options.exportMode.empty() && options.qualityTarget.empty()) {
        return badArguments(command, "bad_arguments", "Give at least one option to change. Run 'plynth help' to list them.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        auto group = std::make_unique<CommandGroup>("Change settings");
        if (options.grid) {
            group->add(std::make_unique<SetGridSizeCommand>(*options.grid));
        }
        if (!options.exportMode.empty()) {
            group->add(std::make_unique<SetExportModeCommand>(
                exportModeFromName(options.exportMode).value_or(ExportMode::Single)));
        }
        if (!options.qualityTarget.empty()) {
            group->add(std::make_unique<SetQualityTargetCommand>(options.qualityTarget));
        }
        if (anyDefault) {
            DefaultSizes sizes = document.project().settings.defaults;
            sizes.doorWidth = options.doorWidth.value_or(sizes.doorWidth);
            sizes.doorHeight = options.doorHeight.value_or(sizes.doorHeight);
            sizes.windowWidth = options.windowWidth.value_or(sizes.windowWidth);
            sizes.windowHeight = options.windowHeight.value_or(sizes.windowHeight);
            sizes.windowSill = options.windowSill.value_or(sizes.windowSill);
            sizes.ceilingHeight = options.newFloorHeight.value_or(sizes.ceilingHeight);
            sizes.wallItemCentre = options.wallItemCentre.value_or(sizes.wallItemCentre);
            group->add(std::make_unique<SetDefaultSizesCommand>(sizes));
        }
        Answer failed;
        if (!runCommand(command, document, std::move(group), failed)) {
            return failed;
        }
        Json result = projectInfoJson(document.folder(), document.project());
        if (!options.qualityTarget.empty()) {
            ExportBudgetReport limits;
            limits.budget = document.project().settings.budget;
            result["quality_target"] = document.project().settings.qualityTarget;
            result["budget"] = exportBudgetToJson(limits).at("limits");
        }
        return success(command, std::move(result));
    });
}

}

std::vector<CommandSpec> projectCommands() {
    CommandSpec create;
    create.words = {"project", "new"};
    create.description = "Create a project in a new or empty folder, optionally with a plan image.";
    create.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<NewOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--image", options->image, "Plan image to use for the first floor (PNG, JPEG or BMP).")
            ->type_name("file");
        sub.add_option("--export", options->exportMode, "Export mode. Default: single.")
            ->type_name("single|grouped")
            ->check(CLI::IsMember({"single", "grouped"}));
        sub.add_option("--grid", options->grid, "Grid size in metres. Default: 0.5.")->type_name("metres");
        sub.add_option("--name", options->name, "Project name. Default: the folder name.")->type_name("text");
        sub.add_flag("--no-agent-guide", options->noAgentGuide, "Do not write the instructions file AGENTS.md into the project.");
        return [options](const RunContext& context) { return projectNew(context, *options); };
    };

    CommandSpec info;
    info.words = {"project", "info"};
    info.description = "Show the settings and contents of a project.";
    info.setup = [](CLI::App& sub) -> Handler {
        auto project = std::make_shared<std::string>();
        addProjectOption(sub, *project);
        return [project](const RunContext& context) { return projectInfo(context, *project); };
    };

    CommandSpec set;
    set.words = {"project", "set"};
    set.description = "Change the grid size, the export mode, the quality target or the default sizes of new openings, floors and wall items.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--grid", options->grid, "Grid size in metres.")->type_name("metres");
        sub.add_option("--export", options->exportMode, "Export mode.")
            ->type_name("single|grouped")
            ->check(CLI::IsMember({"single", "grouped"}));
        sub.add_option("--door-width", options->doorWidth, "Default door width in metres.")->type_name("metres");
        sub.add_option("--door-height", options->doorHeight, "Default door height in metres.")->type_name("metres");
        sub.add_option("--window-width", options->windowWidth, "Default window width in metres.")
            ->type_name("metres");
        sub.add_option("--window-height", options->windowHeight, "Default window height in metres.")
            ->type_name("metres");
        sub.add_option("--window-sill", options->windowSill, "Default window sill height in metres.")
            ->type_name("metres");
        sub.add_option("--new-floor-height", options->newFloorHeight,
                       "Ceiling height for floors made later, in metres.")
            ->type_name("metres");
        sub.add_option("--wall-item-centre", options->wallItemCentre,
                       "How high the centre of a newly mounted wall item goes, in metres.")
            ->type_name("metres");
        sub.add_option("--quality-target", options->qualityTarget,
                       "The quality target of the exports: full (the default, nothing made smaller), pc_high, "
                       "console, mobile or another from 'quality targets'. Its texture caps and counts are written "
                       "into the game budget.")
            ->type_name("target");
        return [options](const RunContext& context) { return projectSet(context, *options); };
    };

    CommandSpec recent;
    recent.words = {"project", "recent"};
    recent.description = "List the recent projects of the app, or take one off the list with --remove.";
    recent.setup = [](CLI::App& sub) -> Handler {
        auto remove = std::make_shared<std::string>();
        sub.add_option("--remove", *remove, "Take this project folder off the list. The folder itself stays.")
            ->type_name("folder");
        return [remove](const RunContext& context) { return projectRecent(context, *remove); };
    };

    CommandSpec saveAs;
    saveAs.words = {"project", "save-as"};
    saveAs.description = "Save the project into another folder, with its plan images. The first folder stays as it is.";
    saveAs.setup = [](CLI::App& sub) -> Handler {
        auto project = std::make_shared<std::string>();
        auto target = std::make_shared<std::string>();
        sub.add_option("folder", *target, "The new project folder. It must not hold a project.")
            ->type_name("folder")
            ->required();
        addProjectOption(sub, *project);
        return [project, target](const RunContext& context) { return projectSaveAs(context, *project, *target); };
    };

    CommandSpec recover;
    recover.words = {"project", "recover"};
    recover.description = "Save the autosave the app left behind as the project. With --discard, throw it away.";
    recover.setup = [](CLI::App& sub) -> Handler {
        auto project = std::make_shared<std::string>();
        auto discard = std::make_shared<bool>(false);
        addProjectOption(sub, *project);
        sub.add_flag("--discard", *discard, "Remove the autosave and keep the saved project.");
        return [project, discard](const RunContext& context) { return projectRecover(context, *project, *discard); };
    };

    return {create, info, set, recent, saveAs, recover};
}

}
