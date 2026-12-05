#include "../CatalogCommon.h"
#include "../Common.h"
#include "../Registry.h"

#include <plynth/core/InteriorStyles.h>
#include <plynth/core/Library.h>
#include <plynth/core/commands/InteriorStyleCommands.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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
    std::string room;
};

struct SaveOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string room;
    std::string name;
    std::string description;
    bool overwrite = false;
};

// The folders interior styles are read from: the samples that ship, and the library's own. A missing library is
// only an error when asked for with --library or when the command needs it.
struct Folders {
    std::filesystem::path samples;
    std::filesystem::path user;
};

// Finds the interior style folders. On error the answer for command is returned in failed.
bool interiorFolders(const std::string& command, const RunContext& context, const std::string& libraryOption,
                     bool needLibrary, Folders& folders, Answer& failed) {
    const std::filesystem::path styles = sampleStylesFolder();
    folders.samples = styles.empty() ? std::filesystem::path() : sampleInteriorStylesFolder(styles);
    MachineSettings settings;
    LibraryPaths paths;
    Answer refusal;
    if (chooseLibraryFolder(command, context, libraryOption, settings, paths, refusal)) {
        folders.user = libraryInteriorStylesFolder(paths.root);
        return true;
    }
    if (!libraryOption.empty() || needLibrary) {
        failed = refusal;
        return false;
    }
    return true;
}

// The answer entry of a style: its file values and whether it ships with Plynth.
Json interiorEntry(const InteriorStyleEntry& entry) {
    Json json = Json::parse(interiorStyleToJson(entry.style));
    json.erase("format");
    json.erase("version");
    json["sample"] = entry.sample;
    return json;
}

// The style list as an answer: the styles and the files that were refused.
Json listJson(const InteriorStyleList& list) {
    Json styles = Json::array();
    for (const InteriorStyleEntry& entry : list.styles) {
        styles.push_back(interiorEntry(entry));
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
    return result;
}

// The failure for a style id that is not in the list.
Answer noSuchStyle(const std::string& command, const std::string& id) {
    return failure(command, fail(ErrorCode::NotFound, "There is no interior style " + id + ". Run 'plynth interior styles' to list them."));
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

// Lists the interior styles.
Answer interiorStyles(const RunContext& context, const ListOptions& options) {
    const std::string command = "interior styles";
    Folders folders;
    Answer failed;
    if (!interiorFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    return success(command, listJson(listInteriorStyles(folders.samples, folders.user)));
}

// Shows one interior style.
Answer interiorShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "interior show";
    Folders folders;
    Answer failed;
    if (!interiorFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    const InteriorStyleList list = listInteriorStyles(folders.samples, folders.user);
    for (const InteriorStyleEntry& entry : list.styles) {
        if (entry.style.id == options.id) {
            return success(command, interiorEntry(entry));
        }
    }
    return noSuchStyle(command, options.id);
}

// Puts an interior style on one room, or on every room and the building, as one undo step.
Answer interiorApply(const RunContext& context, const ApplyOptions& options) {
    const std::string command = "interior apply";
    Folders folders;
    Answer failed;
    if (!interiorFolders(command, context, options.library, false, folders, failed)) {
        return failed;
    }
    if (!registerShapesFor(command, context, options.library, failed)) {
        return failed;
    }
    const InteriorStyleList list = listInteriorStyles(folders.samples, folders.user);
    const InteriorStyle* style = findInteriorStyle(list, options.id);
    if (style == nullptr) {
        return noSuchStyle(command, options.id);
    }
    const std::optional<Id> room = options.room.empty() ? std::nullopt : std::optional<Id>(options.room);
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        if (!runCommand(command, document, std::make_unique<ApplyInteriorStyleCommand>(room, *style), refused)) {
            return refused;
        }
        const Plan& plan = document.project().plan;
        Json rooms = Json::array();
        int fixtureSets = 0;
        for (const Floor& floor : plan.floors) {
            for (const Room& r : floor.rooms) {
                if (room && r.id != *room) continue;
                rooms.push_back(r.id);
                fixtureSets += static_cast<int>(std::count_if(floor.fixtures.begin(), floor.fixtures.end(),
                                                              [&](const FixtureSet& f) { return f.room == r.id; }));
            }
        }
        int windowsFilled = 0;
        if (!room && style->windowFill && !style->windowFill->empty()) {
            for (const Floor& floor : plan.floors) {
                windowsFilled += static_cast<int>(std::count_if(floor.openings.begin(), floor.openings.end(), [&](const Opening& o) {
                    return o.type == OpeningType::Window && o.fill == *style->windowFill;
                }));
            }
        }
        Json result = Json::object();
        result["style"] = style->id;
        result["name"] = style->name;
        result["room"] = room ? Json(*room) : Json(nullptr);
        result["rooms"] = std::move(rooms);
        result["fixture_sets"] = fixtureSets;
        result["building"] = !room;
        result["windows_filled"] = windowsFilled;
        return success(command, std::move(result));
    });
}

// Saves what a room, or the building, looks like inside as an interior style of the library.
Answer interiorSave(const RunContext& context, const SaveOptions& options) {
    const std::string command = "interior save";
    Folders folders;
    Answer failed;
    if (!interiorFolders(command, context, options.library, true, folders, failed)) {
        return failed;
    }
    Document document;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const std::optional<Id> room = options.room.empty() ? std::nullopt : std::optional<Id>(options.room);
    if (room) {
        bool found = false;
        for (const Floor& floor : document.project().plan.floors) {
            found = found || findRoom(floor, *room) != nullptr;
        }
        if (!found) {
            return failure(command, fail(ErrorCode::NotFound, "There is no room " + *room + "."));
        }
    }
    const std::string name = options.name.empty() ? nameFromId(options.id) : options.name;
    const InteriorStyle style = interiorStyleFromProject(document.project(), room, options.id, name, options.description);
    if (const Status saved = saveUserInteriorStyle(folders.user, folders.samples, style, options.overwrite); !saved.ok()) {
        return failure(command, saved);
    }
    InteriorStyleEntry entry;
    entry.style = style;
    Json result = interiorEntry(entry);
    result["file"] = pathToUtf8(folders.user / interiorStyleFileName(style.id));
    return success(command, std::move(result));
}

}

// The interior style commands: list, show, apply and save.
std::vector<CommandSpec> interiorStyleCommands() {
    CommandSpec list;
    list.words = {"interior", "styles"};
    list.description = "List the interior styles: the ones that ship with Plynth (luxury, plain, poor and shack) and the "
                       "ones saved in the library.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return interiorStyles(context, *options); };
    };

    CommandSpec show;
    show.words = {"interior", "show"};
    show.description = "Show one interior style: its materials, false ceiling, ceiling fixtures, trim, light level, "
                       "weathering, ruin amount, window fill and dressing tags.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the interior style.")->type_name("id")->required();
        return [options](const RunContext& context) { return interiorShow(context, *options); };
    };

    CommandSpec apply;
    apply.words = {"interior", "apply"};
    apply.description = "Change the inside look of one room, or of every room and the building, to an interior style "
                        "in one undo step: floor, wall and ceiling materials, false ceiling and ceiling fixtures, and "
                        "for the building also the trim, weathering, ruin amount and window fill. Dressing then "
                        "prefers library assets tagged with the style.";
    apply.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ApplyOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the interior style.")->type_name("id")->required();
        sub.add_option("--room", options->room, "Only this room. Default: every room and the building.")->type_name("id");
        return [options](const RunContext& context) { return interiorApply(context, *options); };
    };

    CommandSpec save;
    save.words = {"interior", "save"};
    save.description = "Save the inside look of a room, or of the first styled room and the building, as an interior "
                       "style in the library, to apply to other rooms and projects.";
    save.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SaveOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id for the new style: lower case letters, digits and _.")->type_name("id")->required();
        sub.add_option("--room", options->room, "Take the look of this room only. Default: the building.")->type_name("id");
        sub.add_option("--name", options->name, "Name shown to people. Default: the id.")->type_name("text");
        sub.add_option("--description", options->description, "One or two sentences about the style.")->type_name("text");
        sub.add_flag("--overwrite", options->overwrite, "Replace a style of the same id that you saved before.");
        return [options](const RunContext& context) { return interiorSave(context, *options); };
    };

    return {list, show, apply, save};
}

}
