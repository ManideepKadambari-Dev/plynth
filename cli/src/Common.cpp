#include "Common.h"
#include "commands/WallFinishOptions.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/EditSession.h>
#include <plynth/core/Facade.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectLock.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/Openings.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Storeys.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth::cli {

void addProjectOption(CLI::App& sub, std::string& value) {
    sub.add_option("--project", value, "Project folder. Default: the current folder.")->type_name("folder");
}

std::filesystem::path resolveProjectFolder(const RunContext& context, const std::string& projectOption) {
    std::filesystem::path folder = context.currentFolder;
    if (!projectOption.empty()) {
        folder = context.currentFolder / pathFromUtf8(projectOption);
    }
    folder = folder.lexically_normal();
    if (!folder.has_filename() && folder.has_parent_path()) {
        folder = folder.parent_path();
    }
    return folder;
}

std::stop_token stopToken(const RunContext& context) {
    return context.host != nullptr ? context.host->stop : std::stop_token{};
}

bool checkLock(const std::string& command, const std::filesystem::path& folder, bool readOnly, Answer& failed) {
    const Status allowed = allowCliCommand(folder, sessionNow(), readOnly);
    if (!allowed.ok()) {
        failed = failure(command, allowed);
        return false;
    }
    return true;
}

bool openProject(const std::string& command, const std::filesystem::path& folder, Document& document, Answer& failed,
                 bool readOnly) {
    if (!checkLock(command, folder, readOnly, failed)) {
        return false;
    }
    const Status status = document.open(folder);
    if (!status.ok()) {
        failed = failure(command, status);
        return false;
    }
    return true;
}

Status saveInPlace(const Document& document, SaveReport* report) {
    Project copy = document.project();
    return saveProject(copy, document.folder(), document.folder(), report);
}

void addSaveWarnings(Answer& answer, const SaveReport& report) {
    for (const std::string& image : report.missingImages) {
        answer.warnings.push_back({"image_missing", "The plan image " + image + " is missing. Its path was kept."});
    }
    addBackup(answer, report.backup.files);
}

void addBackup(Answer& answer, const std::vector<std::filesystem::path>& files) {
    if (files.empty() || !answer.result.is_object()) {
        return;
    }
    Json list = Json::array();
    for (const std::filesystem::path& file : files) {
        list.push_back(pathToUtf8(file));
    }
    answer.result["backup"] = std::move(list);
}

std::vector<std::filesystem::path> backupFiles(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder / pathFromUtf8(kBackupFolderName), ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code kind;
        if (it->is_regular_file(kind)) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

void addNewBackups(Answer& answer, const std::filesystem::path& folder, const std::vector<std::filesystem::path>& before) {
    std::vector<std::filesystem::path> added;
    for (const std::filesystem::path& file : backupFiles(folder)) {
        if (!std::binary_search(before.begin(), before.end(), file)) {
            added.push_back(file);
        }
    }
    addBackup(answer, added);
}

namespace {

// The default sizes as they appear in project info.
Json defaultsJson(const DefaultSizes& sizes) {
    Json defaults = Json::object();
    defaults["ceiling_height"] = sizes.ceilingHeight;
    defaults["door_width"] = sizes.doorWidth;
    defaults["door_height"] = sizes.doorHeight;
    defaults["window_width"] = sizes.windowWidth;
    defaults["window_height"] = sizes.windowHeight;
    defaults["window_sill"] = sizes.windowSill;
    defaults["wall_item_centre"] = sizes.wallItemCentre;
    return defaults;
}

}

Json projectInfoJson(const std::filesystem::path& folder, const Project& project) {
    Json plan = Json::object();
    plan["version"] = kPlanFormatVersion;
    if (project.plan.scale.pixelsPerMetre) {
        plan["pixels_per_metre"] = *project.plan.scale.pixelsPerMetre;
    } else {
        plan["pixels_per_metre"] = nullptr;
    }
    const std::vector<double> levels = floorElevations(project.plan);
    Json floors = Json::array();
    for (std::size_t index = 0; index < project.plan.floors.size(); ++index) {
        const Floor& floor = project.plan.floors[index];
        Json item = Json::object();
        item["id"] = floor.id;
        item["name"] = floor.name;
        bool found = false;
        if (floor.image) {
            item["image"] = *floor.image;
            std::error_code ignored;
            found = std::filesystem::exists(resolveImagePath(folder, *floor.image), ignored);
        } else {
            item["image"] = nullptr;
        }
        item["image_found"] = found;
        item["ceiling_height"] = floor.ceilingHeight;
        const double elevation = index < levels.size() ? levels[index] : 0.0;
        item["elevation"] = std::round(elevation * 1e6) / 1e6;
        item["ground"] = groundLevelFloor(project.plan).id == floor.id;
        item["below_ground"] = elevation < -1e-9;
        item["points"] = floor.points.size();
        item["walls"] = floor.walls.size();
        item["rooms"] = floor.rooms.size();
        item["openings"] = floor.openings.size();
        floors.push_back(std::move(item));
    }
    plan["floors"] = std::move(floors);
    plan["ground_floor"] = project.plan.floors.empty() ? Json(nullptr) : Json(groundLevelFloor(project.plan).id);

    Json result = Json::object();
    result["folder"] = pathToUtf8(folder);
    result["name"] = project.settings.name;
    result["export_mode"] = std::string(exportModeName(project.settings.exportMode));
    result["grid_size"] = project.settings.gridSize;
    result["defaults"] = defaultsJson(project.settings.defaults);
    if (project.settings.qualityTarget != "full") result["quality_target"] = project.settings.qualityTarget;
    result["has_autosave"] = findAutosave(folder).exists;
    result["plan"] = std::move(plan);
    return result;
}

std::string defaultFloorId(const Plan& plan) {
    return plan.floors.empty() ? std::string() : plan.floors.front().id;
}

Answer editProject(const std::string& command, const RunContext& context, const std::string& projectOption,
                   const std::function<Answer(Document&)>& body) {
    const std::filesystem::path folder = resolveProjectFolder(context, projectOption);
    // Held from the load to the save, so a second command cannot load the old plan in between and undo this edit.
    const ProjectWriteLock writeLock(folder);
    if (!writeLock.status().ok()) {
        return failure(command, writeLock.status());
    }
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed)) {
        return failed;
    }
    Answer answer = body(document);
    if (!answer.ok) {
        return answer;
    }
    SaveReport report;
    const Status saved = saveInPlace(document, &report);
    if (!saved.ok()) {
        return failure(command, saved);
    }
    addSaveWarnings(answer, report);
    return answer;
}

bool runCommand(const std::string& command, Document& document, std::unique_ptr<Command> toRun, Answer& failed) {
    const Status run = document.execute(std::move(toRun));
    if (!run.ok()) {
        failed = failure(command, run);
        return false;
    }
    return true;
}

const Floor* resolveFloor(const std::string& command, const Plan& plan, const std::string& floorOption,
                          Answer& failed) {
    const std::string id = floorOption.empty() ? defaultFloorId(plan) : floorOption;
    const Floor* floor = findFloor(plan, id);
    if (floor == nullptr) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no floor " + id + "."));
    }
    return floor;
}

Json pointEntry(const Floor& floor, const Point& point) {
    Json walls = Json::array();
    for (const Wall& wall : floor.walls) {
        if (wall.from == point.id || wall.to == point.id) {
            walls.push_back(wall.id);
        }
    }
    Json entry = Json::object();
    entry["id"] = point.id;
    entry["floor"] = floor.id;
    entry["x"] = point.x;
    entry["y"] = point.y;
    entry["corner_radius"] = point.cornerRadius;
    entry["corner_radius_used"] = cornerRounding(floor, point).radius;
    entry["walls"] = std::move(walls);
    return entry;
}

Json wallEntry(const Floor& floor, const Wall& wall) {
    Json rooms = Json::array();
    for (const Room& room : floor.rooms) {
        if (std::ranges::find(room.walls, wall.id) != room.walls.end()) {
            rooms.push_back(room.id);
        }
    }
    Json onWall = Json::array();
    for (const Opening& opening : floor.openings) {
        if (opening.wall == wall.id) {
            onWall.push_back(opening.id);
        }
    }
    const WallCurve curve = wallCurve(floor, wall);
    Json entry = Json::object();
    entry["id"] = wall.id;
    entry["floor"] = floor.id;
    entry["from"] = wall.from;
    entry["to"] = wall.to;
    entry["thickness"] = wall.thickness;
    if (wall.height) {
        entry["height"] = *wall.height;
    } else {
        entry["height"] = nullptr;
    }
    entry["bulge"] = wall.bulge;
    entry["length"] = wallLength(floor, wall);
    if (curve.curved) {
        entry["radius"] = curve.radius;
    } else {
        entry["radius"] = nullptr;
    }
    entry["height_used"] = wallHeight(floor, wall);
    if (wall.kind != WallKind::Solid) {
        entry["kind"] = std::string(wallKindName(wall.kind));
        entry["beam"] = wall.beam ? Json(*wall.beam) : Json(nullptr);
    }
    if (wall.kind == WallKind::Curtain) {
        const CurtainGrid grid = wall.curtain ? *wall.curtain : CurtainGrid{};
        Json curtain = Json::object();
        curtain["mullion_spacing"] = grid.mullionSpacing;
        curtain["transom_spacing"] = grid.transomSpacing;
        curtain["mullion_width"] = grid.mullionWidth;
        curtain["mullion_depth"] = grid.mullionDepth;
        curtain["frame_material"] = grid.frameMaterial ? Json(*grid.frameMaterial) : Json(nullptr);
        curtain["glass_material"] = grid.glassMaterial ? Json(*grid.glassMaterial) : Json(nullptr);
        curtain["mullion_asset"] = grid.mullionAsset ? Json(grid.mullionAsset->id) : Json(nullptr);
        curtain["panel_asset"] = grid.panelAsset ? Json(grid.panelAsset->id) : Json(nullptr);
        entry["curtain"] = std::move(curtain);
    }
    if (wall.lean != 0.0) {
        entry["lean"] = wall.lean;
    }
    if (wall.batter != 0.0) {
        entry["batter"] = wall.batter;
    }
    addWallFinishEntry(wall, entry);
    entry["rooms"] = std::move(rooms);
    entry["openings"] = std::move(onWall);
    return entry;
}

Json openingEntry(const Floor& floor, const Opening& opening) {
    const Status fit = checkOpeningFit(floor, opening);
    const OpeningPlacement placement = openingPlacement(floor, opening);
    Json centre = Json::object();
    centre["x"] = placement.centre.x;
    centre["y"] = placement.centre.y;
    Json entry = Json::object();
    entry["id"] = opening.id;
    entry["floor"] = floor.id;
    entry["wall"] = opening.wall;
    entry["offset"] = opening.offset;
    entry["type"] = std::string(openingTypeName(opening.type));
    entry["shape"] = opening.shape;
    entry["width"] = opening.width;
    entry["height"] = opening.height;
    entry["sill"] = opening.sill;
    entry["hinge"] = std::string(hingeEndName(opening.hinge));
    entry["swing"] = std::string(wallSideName(opening.swing));
    if (opening.frame) {
        entry["frame"] = *opening.frame;
    } else {
        entry["frame"] = nullptr;
    }
    entry["auto_frame"] = opening.autoFrame;
    if (opening.fill) {
        entry["fill"] = *opening.fill;
    } else {
        entry["fill"] = nullptr;
    }
    Json cornerGlass = Json::array();
    for (const HingeEnd end : {HingeEnd::Start, HingeEnd::End}) {
        if (const std::optional<OpeningCorner> corner = openingCorner(floor, opening, end)) {
            cornerGlass.push_back(corner->opening);
        }
    }
    entry["corner_glass"] = std::move(cornerGlass);
    entry["centre"] = std::move(centre);
    entry["fits"] = fit.ok();
    if (fit.ok()) {
        entry["problem"] = nullptr;
    } else {
        entry["problem"] = fit.message;
    }
    auto toggle = [](const std::optional<bool>& value) { return value ? Json(*value) : Json(nullptr); };
    Json trim = Json::object();
    trim["frame"] = toggle(opening.trim.frame);
    trim["casing"] = toggle(opening.trim.casing);
    trim["sill"] = toggle(opening.trim.sill);
    trim["casing_profile"] = opening.trim.casingProfile ? Json(*opening.trim.casingProfile) : Json(nullptr);
    entry["fit"] = std::string(openingFitName(opening.fit));
    entry["trim"] = std::move(trim);
    entry["plynth_frame"] = plynthFrameOn(opening);
    entry["depth"] = opening.depth ? Json(*opening.depth) : Json(nullptr);
    if (opening.surround) {
        const OpeningSurround& s = *opening.surround;
        Json surround = Json::object();
        surround["depth"] = s.depth;
        surround["width"] = s.width;
        surround["side"] = s.side ? Json(std::string(wallSideName(*s.side))) : Json(nullptr);
        surround["profile"] = s.profile ? Json(*s.profile) : Json(nullptr);
        surround["bottom"] = s.bottom;
        surround["material"] = s.material ? Json(*s.material) : Json(nullptr);
        if (s.asset) {
            surround["asset"] = s.asset->id;
        }
        entry["surround"] = std::move(surround);
    }
    if (opening.corner) {
        entry["corner"] = true;
    }
    if (opening.cornerPost) {
        entry["corner_post"] = *opening.cornerPost;
    }
    if (opening.cornerPostAsset) {
        entry["corner_post_asset"] = opening.cornerPostAsset->id;
    }
    if (opening.stepsAsset) {
        entry["steps_asset"] = opening.stepsAsset->id;
    }
    if (opening.jali) {
        Json jali = Json::object();
        jali["pattern"] = opening.jali->pattern;
        jali["image"] = opening.jali->image ? Json(*opening.jali->image) : Json(nullptr);
        jali["thickness"] = opening.jali->thickness;
        jali["depth"] = opening.jali->depth;
        jali["asset"] = opening.jali->asset ? Json(opening.jali->asset->id) : Json(nullptr);
        entry["jali"] = std::move(jali);
    }
    return entry;
}

Json floorEntry(const Plan& plan, const Floor& floor) {
    Json entry = Json::object();
    entry["id"] = floor.id;
    entry["name"] = floor.name;
    if (floor.image) {
        entry["image"] = *floor.image;
    } else {
        entry["image"] = nullptr;
    }
    entry["ceiling_height"] = floor.ceilingHeight;
    entry["slab_thickness"] = floor.slabThickness;
    Json offset = Json::object();
    offset["x"] = floor.imageOffset.x;
    offset["y"] = floor.imageOffset.y;
    entry["image_offset"] = std::move(offset);
    const std::optional<std::size_t> index = floorIndex(plan, floor.id);
    const std::vector<double> levels = floorElevations(plan);
    const double elevation = index && *index < levels.size() ? levels[*index] : 0.0;
    entry["elevation"] = std::round(elevation * 1e6) / 1e6;
    entry["ground"] = groundLevelFloor(plan).id == floor.id;
    entry["below_ground"] = elevation < -1e-9;
    entry["rise"] = std::round(floorRise(floor) * 1e6) / 1e6;
    Json stairs = Json::array();
    for (const Stair& stair : floor.stairs) {
        stairs.push_back(stair.id);
    }
    entry["stairs"] = std::move(stairs);
    entry["roof_sections"] = roofAreasOf(plan, floor.id).size();
    if (!floor.stepsAtDoors) {
        entry["steps_at_doors"] = false;
    }
    return entry;
}

Answer removeCascade(const std::string& command, const std::string& kind, const RunContext& context,
                     const std::string& projectOption,
                     const Id& id) {
    return editProject(command, context, projectOption, [&](Document& document) {
        if (const Floor* floor = findFloorContaining(document.plan(), id)) {
            std::string actual = "item";
            if (findStair(*floor, id) != nullptr) {
                actual = "stair";
            } else if (findItem(*floor, id) != nullptr) {
                actual = "item";
            } else if (findPoint(*floor, id) != nullptr) {
                actual = "point";
            } else if (findWall(*floor, id) != nullptr) {
                actual = "wall";
            } else if (findRoom(*floor, id) != nullptr) {
                actual = "room";
            } else if (findOpening(*floor, id) != nullptr) {
                actual = "opening";
            } else if (findLight(*floor, id) != nullptr) {
                actual = "light";
            } else if (findCanopy(*floor, id) != nullptr) {
                actual = "canopy";
            } else if (findLightStrip(*floor, id) != nullptr) {
                actual = "light strip";
            } else if (findSlatScreen(*floor, id) != nullptr) {
                actual = "slat screen";
            } else if (findAwning(*floor, id) != nullptr) {
                actual = "awning";
            } else if (findFlat(*floor, id) != nullptr) {
                actual = "flat";
            } else if (findColumn(*floor, id) != nullptr) {
                actual = "column";
            } else if (findLightWell(*floor, id) != nullptr) {
                actual = "light well";
            }
            if (actual != kind) {
                const auto article = [](const std::string& word) { return word == "item" || word == "opening" ? "an " : "a "; };
                const std::string word = actual == "light strip" ? "light-strip"
                                         : actual == "slat screen" ? "slat-screen"
                                         : actual == "light well"  ? "lightwell"
                                                                   : actual;
                return failure(command, fail(ErrorCode::InvalidValue, id + " is " + article(actual) + actual + ", not " +
                                                                          article(kind) + kind + ". Use " + word +
                                                                          " remove."));
            }
        }
        const std::vector<Id> named = {id};
        DeleteBuild build = makeDeleteCommand(document.plan(), named);
        if (!build.status.ok()) {
            return failure(command, build.status);
        }
        Answer failed;
        if (!runCommand(command, document, std::move(build.command), failed)) {
            return failed;
        }
        return success(command, removedJson(build.removes.items, build.removes.detached, build.removes.openings,
                                            build.removes.rooms, build.removes.walls, build.removes.points));
    });
}

std::optional<Answer> refuseStairId(const std::string& command, const std::string& kind, const RunContext& context,
                                    const std::string& projectOption, const Id& id) {
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, projectOption), document, failed, true)) {
        return std::nullopt;
    }
    const Floor* floor = findFloorContaining(document.plan(), id);
    if (floor == nullptr || findStair(*floor, id) == nullptr) {
        return std::nullopt;
    }
    return failure(command, fail(ErrorCode::InvalidValue, id + " is a stair, not " + (kind == "opening" ? "an " : "a ") +
                                                              kind + ". Use stair remove."));
}

Json removedJson(const std::vector<Id>& items, const std::vector<Id>& detached, const std::vector<Id>& openings,
                 const std::vector<Id>& rooms, const std::vector<Id>& walls, const std::vector<Id>& points) {
    Json removed = Json::object();
    removed["items"] = items;
    removed["detached"] = detached;
    removed["openings"] = openings;
    removed["rooms"] = rooms;
    removed["walls"] = walls;
    removed["points"] = points;
    Json result = Json::object();
    result["removed"] = std::move(removed);
    return result;
}

// Runs one part maker on a floor, as the build does, and keeps the problems it reports for the object.
Json partMakerProblems(const Project& project, const Floor& floor, std::string_view makerId, const Id& object) {
    Json problems = Json::array();
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() != makerId) {
            continue;
        }
        PartInput input;
        input.project = &project;
        input.floor = &floor;
        for (std::size_t index = 0; index < project.plan.floors.size(); ++index) {
            if (project.plan.floors[index].id == floor.id) {
                input.floorIndex = index;
            }
        }
        for (const BuildProblem& problem : maker->floorParts(input).problems) {
            if (problem.object != object) {
                continue;
            }
            Json item = Json::object();
            item["code"] = problem.code;
            item["severity"] = std::string(buildSeverityName(problem.severity));
            item["message"] = problem.message;
            problems.push_back(std::move(item));
        }
    }
    return problems;
}

}
