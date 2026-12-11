#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/ExportGroups.h>
#include <plynth/core/Library.h>
#include <plynth/core/Styles.h>
#include <plynth/core/commands/StyleCommands.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>

namespace plynth::cli {

namespace {

struct ListOptions {
    std::string library;
};

struct ShowOptions {
    std::string library;
    std::string id;
};

struct ApplyOptions {
    std::string project;
    std::string library;
    std::string id;
    bool keepOverrides = false;
};

struct SaveOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string name;
    std::string description;
    bool overwrite = false;
};

struct RemoveOptions {
    std::string library;
    std::string id;
};

// The folders styles are read from: the samples that ship, and the library's own. A missing library is only an
// error when asked for with --library or when the command needs it.
struct Folders {
    std::filesystem::path samples;
    std::filesystem::path user;
    bool haveLibrary = false;
};

// Finds the style folders. On error the answer for command is returned in failed.
bool styleFolders(const std::string& command, const RunContext& context, const std::string& libraryOption, bool needLibrary,
                  Folders& folders, Answer& failed) {
    folders.samples = sampleStylesFolder();
    MachineSettings settings;
    LibraryPaths paths;
    Answer refusal;
    if (chooseLibraryFolder(command, context, libraryOption, settings, paths, refusal)) {
        folders.user = libraryStylesFolder(paths.root);
        folders.haveLibrary = true;
        return true;
    }
    if (!libraryOption.empty() || needLibrary) {
        failed = refusal;
        return false;
    }
    return true;
}

// The answer entry of a style: its file values, whether it ships with Plynth, and what in it is not available
// here (a roof type, railing style or trim profile that is not registered).
Json styleEntry(const StyleEntry& entry) {
    Json json = Json::parse(styleToJson(entry.style));
    json.erase("format");
    json.erase("version");
    json["sample"] = entry.sample;
    const Status references = checkStyleReferences(entry.style);
    json["usable"] = references.ok();
    json["problem"] = references.ok() ? Json(nullptr) : Json(references.message);
    return json;
}

// Reads the style list and finds one style, filling failed when there is none.
const Style* chooseStyle(const std::string& command, const StyleList& list, const std::string& id, Answer& failed) {
    const Style* style = findStyle(list, id);
    if (style == nullptr) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no style " + id + ". Run 'plynth style list' to list them."));
    }
    return style;
}

// How many decals of the plan a style laid.
int styleDecals(const Plan& plan) {
    int count = 0;
    for (const Floor& floor : plan.floors) {
        for (const Decal& decal : floor.decals) {
            count += decal.style.has_value() ? 1 : 0;
        }
    }
    return count;
}

// A name for a style saved without one: the id with spaces for underscores and a capital first letter.
std::string nameFromId(const std::string& id) {
    std::string name = id;
    std::replace(name.begin(), name.end(), '_', ' ');
    if (!name.empty()) {
        name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    }
    return name;
}

// Lists the styles.
Answer styleList(const RunContext& context, const ListOptions& options) {
    const std::string command = "style list";
    Folders folders;
    Answer failed;
    if (!styleFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    if (!registerShapesFor(command, context, options.library, failed)) {
        return failed;
    }
    const StyleList list = listStyles(folders.samples, folders.user);
    Json styles = Json::array();
    for (const StyleEntry& entry : list.styles) {
        styles.push_back(styleEntry(entry));
    }
    Json refused = Json::array();
    for (const auto& [file, status] : list.refused) {
        Json item = Json::object();
        item["file"] = file;
        item["code"] = std::string(errorCodeName(status.code));
        item["message"] = status.message;
        refused.push_back(std::move(item));
    }
    Json result = Json::object();
    result["styles"] = std::move(styles);
    result["refused"] = std::move(refused);
    return success(command, std::move(result));
}

// Shows one style.
Answer styleShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "style show";
    Folders folders;
    Answer failed;
    if (!styleFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    if (!registerShapesFor(command, context, options.library, failed)) {
        return failed;
    }
    const StyleList list = listStyles(folders.samples, folders.user);
    for (const StyleEntry& entry : list.styles) {
        if (entry.style.id == options.id) {
            return success(command, styleEntry(entry));
        }
    }
    return failure(command, fail(ErrorCode::NotFound, "There is no style " + options.id + ". Run 'plynth style list' to list them."));
}

// Puts a style on the whole project as one undo step.
Answer styleApply(const RunContext& context, const ApplyOptions& options) {
    const std::string command = "style apply";
    Folders folders;
    Answer failed;
    if (!styleFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    if (!registerShapesFor(command, context, options.library, failed)) {
        return failed;
    }
    const StyleList list = listStyles(folders.samples, folders.user);
    const Style* style = chooseStyle(command, list, options.id, failed);
    if (style == nullptr) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        StyleApplyOptions apply;
        apply.clearOverrides = !options.keepOverrides;
        Answer refused;
        const int styleDecalsBefore = styleDecals(document.plan());
        if (!runCommand(command, document, std::make_unique<ApplyStyleCommand>(*style, apply), refused)) {
            return refused;
        }
        const Project& project = document.project();
        bool variationApplied = false;
        if (style->variation) {
            const std::filesystem::path folder = resolveProjectFolder(context, options.project);
            const ExportOptionsRead read = readExportOptions(folder);
            if (!read.status.ok()) {
                return failure(command, read.status);
            }
            ExportOptions stored = read.options;
            EngineLinkOptions link = engineLinkOptions(stored, kUnrealLinkId);
            variationApplied = applyStyleVariation(*style, link.variation);
            if (variationApplied) {
                stored.links[std::string(kUnrealLinkId)] = link;
                if (const Status written = writeExportOptions(folder, stored); !written.ok()) {
                    return failure(command, written);
                }
            }
        }
        int windows = 0;
        int railings = 0;
        for (const Floor& floor : project.plan.floors) {
            railings += static_cast<int>(floor.railings.size());
            for (const Opening& opening : floor.openings) {
                windows += opening.type == OpeningType::Window ? 1 : 0;
            }
        }
        Json result = Json::object();
        result["style"] = style->id;
        result["name"] = style->name;
        result["cleared_overrides"] = apply.clearOverrides;
        result["materials_set"] = static_cast<int>(style->materials.size());
        result["trim_kinds_set"] = static_cast<int>(style->trim.size());
        result["roof_type"] = style->roof ? Json(project.plan.roof.type) : Json(nullptr);
        result["railing_style"] = style->railingStyle ? Json(*style->railingStyle) : Json(nullptr);
        result["windows_changed"] = style->windows ? windows : 0;
        result["railings_changed"] = style->railingStyle ? railings : 0;
        result["weathering"] = !style->weathering ? Json(nullptr) : style->weathering->off ? Json("off") : Json("set");
        result["decals_added"] = style->decals ? styleDecals(project.plan) : 0;
        result["decals_removed"] = style->decals ? styleDecalsBefore : 0;
        result["variation_applied"] = variationApplied;
        return success(command, std::move(result));
    });
}

// Saves the project's look as a style of the library.
Answer styleSave(const RunContext& context, const SaveOptions& options) {
    const std::string command = "style save";
    Folders folders;
    Answer failed;
    if (!styleFolders(command, context, options.library, true, folders, failed)) {
        return failed;
    }
    Document document;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const std::string name = options.name.empty() ? nameFromId(options.id) : options.name;
    Style style = styleFromProject(document.project(), options.id, name, options.description);
    const ExportOptionsRead read = readExportOptions(resolveProjectFolder(context, options.project));
    if (read.status.ok()) {
        style.variation = styleVariationFrom(engineLinkOptions(read.options, kUnrealLinkId).variation);
    }
    if (const Status saved = saveUserStyle(folders.user, folders.samples, style, options.overwrite); !saved.ok()) {
        return failure(command, saved);
    }
    StyleEntry entry;
    entry.style = style;
    Json result = styleEntry(entry);
    result["file"] = pathToUtf8(folders.user / styleFileName(style.id));
    return success(command, std::move(result));
}

// Removes a style the user saved.
Answer styleRemove(const RunContext& context, const RemoveOptions& options) {
    const std::string command = "style remove";
    Folders folders;
    Answer failed;
    if (!styleFolders(command, context, options.library, true, folders, failed)) {
        return failed;
    }
    if (const Status removed = removeUserStyle(folders.user, folders.samples, options.id); !removed.ok()) {
        return failure(command, removed);
    }
    Json result = Json::object();
    result["removed"] = options.id;
    return success(command, std::move(result));
}

}

std::vector<CommandSpec> styleCommands() {
    CommandSpec list;
    list.words = {"style", "list"};
    list.description = "List the style presets: the ones that ship with Plynth and the ones saved in the library.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return styleList(context, *options); };
    };

    CommandSpec show;
    show.words = {"style", "show"};
    show.description = "Show one style preset: its materials, trim, roof, railing style, window frames, weathering, decals "
                       "and engine variation.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the style.")->type_name("id")->required();
        return [options](const RunContext& context) { return styleShow(context, *options); };
    };

    CommandSpec apply;
    apply.words = {"style", "apply"};
    apply.description = "Change the look of the whole house to a style preset in one undo step: wall, roof and floor "
                        "materials, trim profiles, roof type, railing style and window frames, and weathering, decals and engine variation "
                        "when the style has them. Decals an earlier style laid are replaced; decals you placed stay.";
    apply.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ApplyOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the style.")->type_name("id")->required();
        sub.add_flag("--keep-overrides", options->keepOverrides,
                     "Only change the project defaults. A material set on a single wall, room, roof, stair, deck or "
                     "railing keeps winning there.");
        return [options](const RunContext& context) { return styleApply(context, *options); };
    };

    CommandSpec save;
    save.words = {"style", "save"};
    save.description = "Save the look of the project as a style preset in the library, to apply to other projects.";
    save.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SaveOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id for the new style: lower case letters, digits and _.")->type_name("id")->required();
        sub.add_option("--name", options->name, "Name shown to people. Default: the id.")->type_name("text");
        sub.add_option("--description", options->description, "One or two sentences about the style.")->type_name("text");
        sub.add_flag("--overwrite", options->overwrite, "Replace a style of the same id that you saved before.");
        return [options](const RunContext& context) { return styleSave(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"style", "remove"};
    remove.description = "Remove a style preset you saved in the library. The ones that ship with Plynth stay.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the style.")->type_name("id")->required();
        return [options](const RunContext& context) { return styleRemove(context, *options); };
    };

    return {list, show, apply, save, remove};
}

}
