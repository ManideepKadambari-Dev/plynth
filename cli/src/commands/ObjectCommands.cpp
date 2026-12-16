#include "../Common.h"

#include <plynth/core/PlanClip.h>
#include <plynth/core/PlanObjects.h>
#include <plynth/core/commands/ClipboardCommands.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/MoveObjectsCommands.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

// How a command names the objects it works on: ids, a rectangle on a floor, or every object of a floor.
struct Choice {
    std::string project;
    std::string floor;
    std::vector<std::string> ids;
    std::string rect;
    bool all = false;
};

struct MoveOptions {
    Choice choice;
    std::string offset;
};

struct CopyOptions {
    Choice choice;
    std::string out;
};

struct PasteOptions {
    std::string project;
    std::string floor;
    std::string clip;
    std::string offset;
};

struct DuplicateOptions {
    Choice choice;
    std::string offset;
};

// Reads exactly count numbers separated by commas. False for anything else.
bool parseNumbers(const std::string& text, std::size_t count, std::vector<double>& out) {
    out.clear();
    std::stringstream stream(text);
    std::string part;
    while (std::getline(stream, part, ',')) {
        try {
            std::size_t used = 0;
            const double value = std::stod(part, &used);
            while (used < part.size() && part[used] == ' ') {
                ++used;
            }
            if (used != part.size() || !std::isfinite(value)) {
                return false;
            }
            out.push_back(value);
        } catch (const std::exception&) {
            return false;
        }
    }
    return out.size() == count && text.find(",,") == std::string::npos && !text.empty() && text.back() != ',';
}

// Reads "dx,dy" in metres.
bool parseOffset(const std::string& text, Vec2& offset) {
    std::vector<double> numbers;
    if (!parseNumbers(text, 2, numbers)) {
        return false;
    }
    offset = {numbers[0], numbers[1]};
    return true;
}

// One object as it is listed.
Json objectEntry(const Plan& plan, const ObjectRef& object) {
    Json entry = Json::object();
    entry["id"] = object.id;
    entry["kind"] = std::string(objectKindName(object.kind));
    entry["floor"] = object.floor;
    entry["label"] = objectLabel(plan, object);
    return entry;
}

Json objectList(const Plan& plan, const std::vector<ObjectRef>& objects) {
    Json list = Json::array();
    for (const ObjectRef& object : objects) {
        list.push_back(objectEntry(plan, object));
    }
    return list;
}

// Finds the objects the options name. False, with failed filled, when the options are wrong or an id is unknown.
bool chooseObjects(const std::string& command, const Plan& plan, const Choice& choice, std::vector<ObjectRef>& objects,
                   Answer& failed) {
    const int modes = (choice.ids.empty() ? 0 : 1) + (choice.rect.empty() ? 0 : 1) + (choice.all ? 1 : 0);
    if (modes != 1) {
        failed = badArguments(command, "bad_arguments",
                              "Name the objects with --id, or choose a floor with --rect x0,y0,x1,y1 or --all. Use one of the three.");
        return false;
    }
    objects.clear();
    if (!choice.ids.empty()) {
        for (const std::string& id : choice.ids) {
            const std::optional<ObjectRef> found = findObject(plan, id);
            if (!found) {
                failed = failure(command, fail(ErrorCode::NotFound, "There is no plan object with the id " + id + "."));
                return false;
            }
            objects.push_back(*found);
        }
        return true;
    }
    const Floor* floor = resolveFloor(command, plan, choice.floor, failed);
    if (floor == nullptr) {
        return false;
    }
    if (choice.all) {
        objects = objectsOnFloor(plan, floor->id);
        return true;
    }
    std::vector<double> numbers;
    if (!parseNumbers(choice.rect, 4, numbers)) {
        failed = badArguments(command, "bad_arguments",
                              "The rectangle \"" + choice.rect + "\" is not four numbers such as 0,0,6,4 (x0,y0,x1,y1 in metres).");
        return false;
    }
    objects = objectsInRect(plan, floor->id, PlanRect{{numbers[0], numbers[1]}, {numbers[2], numbers[3]}});
    return true;
}

// The ids of objects, for the commands that take ids.
std::vector<Id> idsOf(const std::vector<ObjectRef>& objects) {
    std::vector<Id> ids;
    for (const ObjectRef& object : objects) {
        ids.push_back(object.id);
    }
    return ids;
}

// The answer for a choice that matched nothing.
Answer nothingChosen(const std::string& command) {
    return failure(command, fail(ErrorCode::NotFound, "No plan object matches the choice."));
}

Answer objectsList(const RunContext& context, const Choice& choice) {
    const std::string command = "objects list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, choice.project), document, failed, true)) {
        return failed;
    }
    std::vector<ObjectRef> objects;
    if (!chooseObjects(command, document.plan(), choice, objects, failed)) {
        return failed;
    }
    Json result = Json::object();
    result["count"] = static_cast<int>(objects.size());
    result["objects"] = objectList(document.plan(), objects);
    return success(command, std::move(result));
}

Answer objectsMove(const RunContext& context, const MoveOptions& options) {
    const std::string command = "objects move";
    Vec2 offset;
    if (!parseOffset(options.offset, offset)) {
        return badArguments(command, "bad_arguments",
                            "The offset \"" + options.offset + "\" is not two numbers such as 1,0 (write --offset=-1,0 when it starts with a minus).");
    }
    return editProject(command, context, options.choice.project, [&](Document& document) {
        std::vector<ObjectRef> objects;
        Answer failed;
        if (!chooseObjects(command, document.plan(), options.choice, objects, failed)) {
            return failed;
        }
        if (objects.empty()) {
            return nothingChosen(command);
        }
        MoveBuild build = makeMoveCommand(document.plan(), idsOf(objects), offset);
        if (!build.status.ok()) {
            return failure(command, build.status);
        }
        if (!runCommand(command, document, std::move(build.command), failed)) {
            return failed;
        }
        Json result = Json::object();
        result["offset"] = Json::array({offset.x, offset.y});
        result["count"] = static_cast<int>(build.moved.size());
        result["moved"] = objectList(document.plan(), build.moved);
        return success(command, std::move(result));
    });
}

// The ids a delete removed, by group, leaving out the groups that are empty.
Json removedGroups(const DeleteSet& set) {
    Json out = Json::object();
    const auto add = [&](const char* name, const std::vector<Id>& ids) {
        if (!ids.empty()) {
            out[name] = ids;
        }
    };
    add("items", set.items);
    add("detached_items", set.detached);
    add("openings", set.openings);
    add("rooms", set.rooms);
    add("walls", set.walls);
    add("points", set.points);
    add("stairs", set.stairs);
    add("lights", set.lights);
    add("canopies", set.canopies);
    add("light_strips", set.lightStrips);
    add("decks", set.decks);
    add("railings", set.railings);
    add("dormers", set.dormers);
    add("site", set.site);
    add("cladding", set.cladding);
    add("slat_screens", set.slatScreens);
    add("columns", set.columns);
    add("pergolas", set.pergolas);
    add("awnings", set.awnings);
    add("bands", set.bands);
    add("light_wells", set.lightWells);
    add("bay_windows", set.bayWindows);
    add("floor_voids", set.voids);
    add("fixture_sets", set.fixtureSets);
    add("decals", set.decals);
    add("shells", set.shells);
    add("flats", set.flats);
    return out;
}

Answer objectsDelete(const RunContext& context, const Choice& choice) {
    const std::string command = "objects delete";
    return editProject(command, context, choice.project, [&](Document& document) {
        std::vector<ObjectRef> objects;
        Answer failed;
        if (!chooseObjects(command, document.plan(), choice, objects, failed)) {
            return failed;
        }
        if (objects.empty()) {
            return nothingChosen(command);
        }
        DeleteBuild build = makeDeleteCommand(document.plan(), idsOf(objects));
        if (!build.status.ok()) {
            return failure(command, build.status);
        }
        const DeleteSet removes = build.removes;
        if (!runCommand(command, document, std::move(build.command), failed)) {
            return failed;
        }
        Json result = Json::object();
        result["count"] = static_cast<int>(objects.size());
        result["removed"] = removedGroups(removes);
        return success(command, std::move(result));
    });
}

// The text of a file, or empty with failed filled.
bool readTextFile(const std::string& command, const std::filesystem::path& file, std::string& text, Answer& failed) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        failed = failure(command, fail(ErrorCode::CannotRead, "The file " + file.generic_string() + " could not be opened."));
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

Answer objectsCopy(const RunContext& context, const CopyOptions& options) {
    const std::string command = "objects copy";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.choice.project), document, failed, true)) {
        return failed;
    }
    std::vector<ObjectRef> objects;
    if (!chooseObjects(command, document.plan(), options.choice, objects, failed)) {
        return failed;
    }
    if (objects.empty()) {
        return nothingChosen(command);
    }
    const ClipBuild build = copyObjects(document.plan(), idsOf(objects));
    if (!build.status.ok()) {
        return failure(command, build.status);
    }
    const Json clip = clipToJson(build.clip);
    Json result = Json::object();
    result["count"] = static_cast<int>(objects.size());
    result["from_floor"] = build.clip.fromFloor;
    result["anchors"] = build.clip.anchors;
    if (options.out.empty()) {
        result["clip"] = clip;
        return success(command, std::move(result));
    }
    const std::filesystem::path file = (context.currentFolder / pathFromUtf8(options.out)).lexically_normal();
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        return failure(command, fail(ErrorCode::CannotWrite, "The file " + file.generic_string() + " could not be written."));
    }
    out << clip.dump(2) << '\n';
    out.close();
    if (!out) {
        return failure(command, fail(ErrorCode::CannotWrite, "The file " + file.generic_string() + " could not be written."));
    }
    result["file"] = file.generic_string();
    return success(command, std::move(result));
}

// What a paste or a duplicate did.
Json pasteResult(const Plan& plan, const PasteObjectsCommand& command, Vec2 offset) {
    Json result = Json::object();
    result["offset"] = Json::array({offset.x, offset.y});
    result["count"] = static_cast<int>(command.pasted().size());
    result["pasted"] = objectList(plan, command.pasted());
    result["skipped"] = command.skipped();
    return result;
}

Answer objectsPaste(const RunContext& context, const PasteOptions& options) {
    const std::string command = "objects paste";
    if (options.clip.empty()) {
        return badArguments(command, "bad_arguments", "Give the clip file with --clip.");
    }
    std::optional<Vec2> given;
    if (!options.offset.empty()) {
        Vec2 offset;
        if (!parseOffset(options.offset, offset)) {
            return badArguments(command, "bad_arguments",
                                "The offset \"" + options.offset + "\" is not two numbers such as 1,0 (write --offset=-1,0 when it starts with a minus).");
        }
        given = offset;
    }
    std::string text;
    Answer failed;
    if (!readTextFile(command, (context.currentFolder / pathFromUtf8(options.clip)).lexically_normal(), text, failed)) {
        return failed;
    }
    const Json json = Json::parse(text, nullptr, false);
    if (json.is_discarded()) {
        return failure(command, fail(ErrorCode::BadFile, "The clip file is not valid JSON."));
    }
    ClipRead read = clipFromJson(json);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        Vec2 offset{0.0, 0.0};
        if (given) {
            offset = *given;
        } else {
            // A clip pasted into the project it came from is moved a little, so the copy does not hide the original.
            for (const ObjectRef& object : objectsOnFloor(read.clip.plan, read.clip.fromFloor)) {
                const bool anchor = std::find(read.clip.anchors.begin(), read.clip.anchors.end(), object.id) != read.clip.anchors.end();
                if (!anchor && findObject(document.plan(), object.id)) {
                    offset = {kPasteOffset, kPasteOffset};
                    break;
                }
            }
        }
        auto made = std::make_unique<PasteObjectsCommand>(read.clip, floor->id, offset);
        const PasteObjectsCommand* raw = made.get();
        Answer failedRun;
        if (!runCommand(command, document, std::move(made), failedRun)) {
            return failedRun;
        }
        return success(command, pasteResult(document.plan(), *raw, offset));
    });
}

Answer objectsDuplicate(const RunContext& context, const DuplicateOptions& options) {
    const std::string command = "objects duplicate";
    Vec2 offset{kPasteOffset, kPasteOffset};
    if (!options.offset.empty() && !parseOffset(options.offset, offset)) {
        return badArguments(command, "bad_arguments",
                            "The offset \"" + options.offset + "\" is not two numbers such as 1,0 (write --offset=-1,0 when it starts with a minus).");
    }
    return editProject(command, context, options.choice.project, [&](Document& document) {
        std::vector<ObjectRef> objects;
        Answer failed;
        if (!chooseObjects(command, document.plan(), options.choice, objects, failed)) {
            return failed;
        }
        if (objects.empty()) {
            return nothingChosen(command);
        }
        DuplicateBuild build = makeDuplicateCommand(document.plan(), idsOf(objects), offset);
        if (!build.status.ok()) {
            return failure(command, build.status);
        }
        const PasteObjectsCommand* raw = build.command.get();
        if (!runCommand(command, document, std::move(build.command), failed)) {
            return failed;
        }
        return success(command, pasteResult(document.plan(), *raw, offset));
    });
}

// Adds the options that choose the objects.
void addChoiceOptions(CLI::App& sub, Choice& choice) {
    addProjectOption(sub, choice.project);
    sub.add_option("--id", choice.ids, "The id of a plan object. Repeat it for more.")->type_name("id");
    sub.add_option("--floor", choice.floor, "With --rect or --all: the floor. Default: the first floor.")->type_name("id");
    sub.add_option("--rect", choice.rect,
                   "Every object of the floor that lies wholly inside this rectangle, in metres: x0,y0,x1,y1 (write "
                   "--rect=-1,-1,6,4 when it starts with a minus).")
        ->type_name("x0,y0,x1,y1");
    sub.add_flag("--all", choice.all, "Every object of the floor.");
}

}

std::vector<CommandSpec> objectCommands() {
    CommandSpec list;
    list.words = {"objects", "list"};
    list.description = "List plan objects with their kind and a plain label: by id, by a rectangle on a floor, or all of a floor.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<Choice>();
        addChoiceOptions(sub, *options);
        return [options](const RunContext& context) { return objectsList(context, *options); };
    };

    CommandSpec move;
    move.words = {"objects", "move"};
    move.description = "Move plan objects by an offset in metres, as one undo step. Points, walls and rooms move their points; "
                       "openings slide along their wall.";
    move.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<MoveOptions>();
        addChoiceOptions(sub, options->choice);
        sub.add_option("--offset", options->offset, "How far to move: dx,dy in metres (write --offset=-1,0 when it starts with a minus).")
            ->type_name("dx,dy")
            ->required();
        return [options](const RunContext& context) { return objectsMove(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"objects", "delete"};
    remove.description = "Delete plan objects and what depends on them, as one undo step.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<Choice>();
        addChoiceOptions(sub, *options);
        return [options](const RunContext& context) { return objectsDelete(context, *options); };
    };

    CommandSpec copy;
    copy.words = {"objects", "copy"};
    copy.description = "Copy plan objects into a clip: written to a file with --out, or printed. The project is not changed.";
    copy.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CopyOptions>();
        addChoiceOptions(sub, options->choice);
        sub.add_option("--out", options->out, "The clip file to write. Without it the clip is in the answer.")->type_name("file");
        return [options](const RunContext& context) { return objectsCopy(context, *options); };
    };

    CommandSpec paste;
    paste.words = {"objects", "paste"};
    paste.description = "Paste a clip onto a floor, in this project or another, as one undo step. Every object gets a new id.";
    paste.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<PasteOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--clip", options->clip, "The clip file made by objects copy.")->type_name("file")->required();
        sub.add_option("--floor", options->floor, "The floor to paste onto. Default: the first floor.")->type_name("id");
        sub.add_option("--offset", options->offset,
                       "Move the copies by dx,dy metres. Default: 0.5,0.5 in the project the clip came from, else 0,0.")
            ->type_name("dx,dy");
        return [options](const RunContext& context) { return objectsPaste(context, *options); };
    };

    CommandSpec duplicate;
    duplicate.words = {"objects", "duplicate"};
    duplicate.description = "Copy plan objects and paste them on the same floor in one step, 0.5 m along x and y by default.";
    duplicate.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<DuplicateOptions>();
        addChoiceOptions(sub, options->choice);
        sub.add_option("--offset", options->offset, "Move the copies by dx,dy metres. Default: 0.5,0.5.")->type_name("dx,dy");
        return [options](const RunContext& context) { return objectsDuplicate(context, *options); };
    };

    return {list, move, remove, copy, paste, duplicate};
}

}
