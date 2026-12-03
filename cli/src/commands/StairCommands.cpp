#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/StairAssets.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/ItemOverrides.h>
#include <plynth/core/catalog/StairAssetInfo.h>
#include <plynth/core/commands/StairAssetCommands.h>
#include <plynth/core/commands/StairCommands.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct EditOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string floor;
    std::optional<double> x;
    std::optional<double> y;
    std::optional<double> rotation;
    std::string type;
    std::optional<double> width;
    std::string turn;
    std::string material; // an id, or none
    std::string rise;     // metres, or none
    std::string cheeks;   // on or off
    std::string railing;  // on or off
    std::string toFloor;       // a floor id, or none
    std::string landingStart;  // metres, or none
    std::string landingEnd;    // metres, or none
    bool down = false;         // mark the stair down
    bool up = false;           // mark the stair up again
    std::string asset;    // a catalog asset id, or none
    std::optional<double> assetTop;
};

struct LookOptions {
    std::string project;
    std::string library;
    std::string id;
    bool reset = false;
};

struct MaterialOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string slot;
    std::string material;
};

struct HideOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string part;
    bool show = false;
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// Rounds to a tenth of a millimetre so answers do not carry floating point noise.
double rounded(double value) {
    return std::round(value * 1e4) / 1e4;
}

// A plan position as [x, y].
Json pointJson(const Vec2& point) {
    Json json = Json::array();
    json.push_back(rounded(point.x));
    json.push_back(rounded(point.y));
    return json;
}

// The asset of a stair as the plan keeps it, with how far it is stretched to meet the floor above. Null without one.
Json assetJson(const Stair& stair, const StairLayout& layout) {
    if (!stair.asset) {
        return nullptr;
    }
    const StairAsset& asset = *stair.asset;
    Json json = Json::object();
    json["id"] = asset.id;
    Json size = Json::object();
    size["width"] = asset.size.width;
    size["depth"] = asset.size.depth;
    size["height"] = asset.size.height;
    json["size"] = std::move(size);
    json["top"] = asset.top;
    json["stretch"] = std::round(stairAssetStretch(stair, layout.rise) * 1e4) / 1e4;
    json["scale_z"] = std::round(stairAssetScaleZ(stair, layout.rise) * 1e4) / 1e4;
    Json materials = Json::array();
    for (const ItemMaterial& entry : asset.materials) {
        Json item = Json::object();
        item["slot"] = entry.slot;
        item["material"] = entry.material;
        materials.push_back(std::move(item));
    }
    json["materials"] = std::move(materials);
    json["hidden_parts"] = asset.hiddenParts;
    return json;
}

// The stair entry shared by the stair commands: values, the heights worked out from the floors, the footprint
// on the plan and the problems the build would report.
Json stairEntry(const Project& project, const Floor& floor, const Stair& stair) {
    const Plan& plan = project.plan;
    const StairLayout layout = stairLayout(plan, floor, stair);
    Json entry = Json::object();
    entry["id"] = stair.id;
    entry["floor"] = floor.id;
    if (layout.status.ok() && !layout.toFloor.empty()) {
        entry["to_floor"] = layout.toFloor;
    } else {
        entry["to_floor"] = nullptr;
    }
    entry["type"] = stair.type;
    entry["x"] = stair.x;
    entry["y"] = stair.y;
    entry["rotation"] = stair.rotation;
    entry["width"] = stair.width;
    entry["turn"] = std::string(stairTurnName(stair.turn));
    if (stair.material) {
        entry["material"] = *stair.material;
    } else {
        entry["material"] = nullptr;
    }
    entry["outside"] = stair.rise.has_value();
    entry["cheeks"] = stair.cheeks;
    entry["railing"] = stair.railing;
    if (stair.toFloor) {
        entry["reaches_floor"] = *stair.toFloor;
        Json flights = Json::array();
        for (const Floor& other : plan.floors) {
            for (const Stair& flight : continuedStairs(plan, other)) {
                if (flight.id == stair.id) {
                    flights.push_back(other.id);
                }
            }
        }
        entry["flight_floors"] = std::move(flights);
    }
    if (stair.landingStart) {
        entry["landing_start"] = *stair.landingStart;
    }
    if (stair.landingEnd) {
        entry["landing_end"] = *stair.landingEnd;
    }
    if (stair.down) {
        entry["down"] = true;
    }
    if (stair.rise) {
        entry["own_rise"] = *stair.rise;
    } else {
        entry["own_rise"] = nullptr;
    }
    entry["ramp"] = isRampLayout(layout);
    entry["asset"] = assetJson(stair, layout);
    entry["rise"] = rounded(layout.rise);
    entry["riser_count"] = layout.riserCount;
    entry["riser"] = std::round(layout.riser * 1e5) / 1e5;
    entry["going"] = layout.going;
    entry["length"] = rounded(layout.length);
    Json footprint = Json::array();
    for (const Vec2& point : layout.footprint) {
        footprint.push_back(pointJson(point));
    }
    entry["footprint"] = std::move(footprint);
    if (layout.status.ok()) {
        entry["arrival"] = pointJson(layout.arrival);
    } else {
        entry["arrival"] = nullptr;
    }
    Json problems = Json::array();
    for (const StairProblem& problem : stairProblems(plan, floor)) {
        if (problem.stair != stair.id) {
            continue;
        }
        Json item = Json::object();
        item["code"] = problem.code;
        item["severity"] = problem.error ? "error" : "warning";
        item["message"] = problem.message;
        problems.push_back(std::move(item));
    }
    for (auto& item : partMakerProblems(project, floor, "stair_cheeks", stair.id)) {
        problems.push_back(std::move(item));
    }
    entry["problems"] = std::move(problems);
    return entry;
}

// The stair entry of a stair that is in the plan.
Json stairEntryById(const Project& project, const Id& id) {
    for (const Floor& floor : project.plan.floors) {
        if (const Stair* stair = findStair(floor, id)) {
            return stairEntry(project, floor, *stair);
        }
    }
    return Json::object();
}

// Checks a material id against the library, as material set does. Not used for none.
bool checkMaterial(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    if (options.material.empty() || options.material == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, options.material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Reads the library info of the asset a stair uses: the asset must be in the library and not broken.
bool readAssetInfoFor(const std::string& command, const RunContext& context, const std::string& libraryOption,
                      const std::string& assetId, AssetInfo& info, Answer& failed) {
    OpenedCatalog opened;
    if (!openCatalog(command, context, libraryOption, opened, failed)) {
        return false;
    }
    const std::optional<AssetRecord> record = opened.catalog->asset(assetId);
    if (!record) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no asset " + assetId + " in the library."));
        return false;
    }
    if (record->state == AssetState::Broken) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The asset " + assetId + " is broken: " + record->problem));
        return false;
    }
    const AssetInfoRead read = readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    info = read.info;
    return true;
}

// Makes the StairAsset for the --asset value, with --asset-top applied, before anything is opened for writing.
// chosen stays empty for no --asset and for none. False with failed filled for an unknown, broken or unmeasured
// asset, and for --asset-top next to none.
bool chooseStairAsset(const std::string& command, const RunContext& context, const EditOptions& options,
                      std::optional<StairAsset>& chosen, Answer& failed) {
    if (options.asset.empty() || options.asset == "none") {
        if (options.asset == "none" && options.assetTop) {
            failed = badArguments(command, "bad_arguments", "--asset-top needs an asset, not --asset none.");
            return false;
        }
        return true;
    }
    if (!checkIdArgument(command, options.asset, failed)) {
        return false;
    }
    AssetInfo info;
    if (!readAssetInfoFor(command, context, options.library, options.asset, info, failed)) {
        return false;
    }
    const StairAssetPick pick = stairAssetFor(info);
    if (!pick.status.ok()) {
        failed = failure(command, pick.status);
        return false;
    }
    chosen = pick.asset;
    if (options.assetTop) {
        chosen->top = *options.assetTop;
    }
    return true;
}

// Reads the --rise value: none, or a number of metres. False for anything else.
bool parseRise(const std::string& text, std::optional<double>& rise) {
    if (text == "none") {
        rise.reset();
        return true;
    }
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !std::isfinite(value)) {
            return false;
        }
        rise = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Checks the --rise value before anything is opened. Fills failed when it is not none or a number.
bool checkRise(const std::string& command, const EditOptions& options, Answer& failed) {
    std::optional<double> rise;
    if (options.rise.empty() || parseRise(options.rise, rise)) {
        return true;
    }
    failed = badArguments(command, "bad_arguments", "The rise must be a number of metres, or none.");
    return false;
}

// Reads a landing depth: none, or a number of metres. False for anything else.
bool parseLanding(const std::string& text, std::optional<double>& depth) {
    return parseRise(text, depth);
}

// Checks the landing values before anything is opened. Fills failed when one is not none or a number.
bool checkLandings(const std::string& command, const EditOptions& options, Answer& failed) {
    std::optional<double> depth;
    for (const std::string* text : {&options.landingStart, &options.landingEnd}) {
        if (!text->empty() && !parseLanding(*text, depth)) {
            failed = badArguments(command, "bad_arguments", "A landing depth must be a number of metres, or none.");
            return false;
        }
    }
    return true;
}

// Puts the options that were given into a stair.
void applyOptions(const EditOptions& options, Stair& stair) {
    if (options.x) {
        stair.x = *options.x;
    }
    if (options.y) {
        stair.y = *options.y;
    }
    if (options.rotation) {
        stair.rotation = *options.rotation;
    }
    if (!options.type.empty()) {
        stair.type = options.type;
    }
    if (options.width) {
        stair.width = *options.width;
    }
    if (!options.turn.empty()) {
        stair.turn = stairTurnFromName(options.turn).value_or(stair.turn);
    }
    if (options.material == "none") {
        stair.material.reset();
    } else if (!options.material.empty()) {
        stair.material = options.material;
    }
    if (!options.rise.empty()) {
        parseRise(options.rise, stair.rise);
    }
    if (!options.cheeks.empty()) {
        stair.cheeks = options.cheeks == "on";
    }
    if (!options.railing.empty()) {
        stair.railing = options.railing == "on";
    }
    if (options.toFloor == "none") {
        stair.toFloor.reset();
    } else if (!options.toFloor.empty()) {
        stair.toFloor = options.toFloor;
    }
    if (!options.landingStart.empty()) {
        parseLanding(options.landingStart, stair.landingStart);
    }
    if (!options.landingEnd.empty()) {
        parseLanding(options.landingEnd, stair.landingEnd);
    }
    if (options.down) {
        stair.down = true;
    }
    if (options.up) {
        stair.down = false;
    }
}

// Adds a stair or ramp to a floor. It goes up to the next floor, or by its own rise.
Answer stairAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "stair add";
    Answer refused;
    if (!checkRise(command, options, refused) || !checkLandings(command, options, refused) ||
        !checkMaterial(command, context, options, refused)) {
        return refused;
    }
    if (options.assetTop && (options.asset.empty() || options.asset == "none")) {
        return badArguments(command, "bad_arguments", "--asset-top needs --asset.");
    }
    std::optional<StairAsset> chosen;
    if (!chooseStairAsset(command, context, options, chosen, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
        if (floor == nullptr) {
            return failed;
        }
        const Id floorId = floor->id;
        Stair stair;
        applyOptions(options, stair);
        stair.asset = chosen;
        auto add = std::make_unique<AddStairCommand>(floorId, stair);
        const AddStairCommand* raw = add.get();
        if (!runCommand(command, document, std::move(add), failed)) {
            return failed;
        }
        return success(command, stairEntryById(document.project(), raw->newStairId()));
    });
}

// Changes the values of a stair that were given.
Answer stairSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "stair set";
    if (!options.x && !options.y && !options.rotation && options.type.empty() && !options.width &&
        options.turn.empty() && options.material.empty() && options.rise.empty() && options.cheeks.empty() &&
        options.railing.empty() && options.toFloor.empty() && options.landingStart.empty() &&
        options.landingEnd.empty() && !options.down && !options.up && options.asset.empty() && !options.assetTop) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --x, --y, --rot, --type, --width, --turn, --material, --rise, "
                            "--cheeks, --railing, --to-floor, --landing-start, --landing-end, --down, --up, --asset and --asset-top.");
    }
    if (options.down && options.up) {
        return badArguments(command, "bad_arguments", "Give --down or --up, not both.");
    }
    Answer refused;
    if (!checkRise(command, options, refused) || !checkLandings(command, options, refused) ||
        !checkMaterial(command, context, options, refused)) {
        return refused;
    }
    std::optional<StairAsset> chosen;
    if (!chooseStairAsset(command, context, options, chosen, refused)) {
        return refused;
    }
    const bool otherValues = options.x || options.y || options.rotation || !options.type.empty() || options.width ||
                             !options.turn.empty() || !options.material.empty() || !options.rise.empty() ||
                             !options.cheeks.empty() || !options.railing.empty() || !options.toFloor.empty() ||
                             !options.landingStart.empty() || !options.landingEnd.empty() || options.down || options.up;
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Stair* current = nullptr;
        for (const Floor& floor : document.plan().floors) {
            if (const Stair* found = findStair(floor, options.id)) {
                current = found;
            }
        }
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no stair " + options.id + "."));
        }
        Stair values = *current;
        applyOptions(options, values);
        if (otherValues &&
            !runCommand(command, document, std::make_unique<SetStairCommand>(options.id, values), failed)) {
            return failed;
        }
        if (options.asset == "none") {
            if (!runCommand(command, document, std::make_unique<SetStairAssetCommand>(options.id, std::nullopt),
                            failed)) {
                return failed;
            }
        } else if (chosen) {
            if (!runCommand(command, document, std::make_unique<SetStairAssetCommand>(options.id, chosen), failed)) {
                return failed;
            }
        } else if (options.assetTop &&
                   !runCommand(command, document,
                               std::make_unique<SetStairAssetTopCommand>(options.id, *options.assetTop), failed)) {
            return failed;
        }
        return success(command, stairEntryById(document.project(), options.id));
    });
}

// Finds a stair and its floor by id. False with failed filled for an unknown id.
bool locateStair(const std::string& command, const Plan& plan, const Id& id, const Floor*& floor, const Stair*& stair,
                 Answer& failed) {
    for (const Floor& candidate : plan.floors) {
        if (const Stair* found = findStair(candidate, id)) {
            floor = &candidate;
            stair = found;
            return true;
        }
    }
    failed = failure(command, fail(ErrorCode::NotFound, "There is no stair " + id + "."));
    return false;
}

// Like locateStair, and the stair must be built from an asset.
bool locateAssetStair(const std::string& command, const Plan& plan, const Id& id, const Floor*& floor,
                      const Stair*& stair, Answer& failed) {
    if (!locateStair(command, plan, id, floor, stair, failed)) {
        return false;
    }
    if (!stair->asset) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "Stair " + id + " is not built from an asset."));
        return false;
    }
    return true;
}

// The material set on a slot of a stair's asset, or null.
Json slotMaterialJson(const StairAsset& asset, const std::string& slot) {
    for (const ItemMaterial& entry : asset.materials) {
        if (entry.slot == slot) {
            return entry.material;
        }
    }
    return nullptr;
}

// The look of a stair's asset: each slot with its material and each part with whether it is hidden. info is null
// when the asset is not known. Slots and parts the stair holds but the asset no longer has show in_asset false.
Json lookEntry(const Stair& stair, const AssetInfo* info) {
    const StairAsset& asset = *stair.asset;
    Json slots = Json::array();
    std::vector<std::string> seen;
    if (info != nullptr) {
        for (const std::string& slot : info->materials) {
            Json entry = Json::object();
            entry["slot"] = slot;
            entry["material"] = slotMaterialJson(asset, slot);
            entry["in_asset"] = true;
            slots.push_back(std::move(entry));
            seen.push_back(slot);
        }
    }
    for (const ItemMaterial& own : asset.materials) {
        if (std::ranges::find(seen, own.slot) == seen.end()) {
            Json entry = Json::object();
            entry["slot"] = own.slot;
            entry["material"] = own.material;
            entry["in_asset"] = info != nullptr ? Json(false) : Json(nullptr);
            slots.push_back(std::move(entry));
        }
    }
    const bool partsKnown = info != nullptr && info->parts.has_value();
    Json parts = Json::array();
    std::vector<std::string> seenParts;
    if (partsKnown) {
        for (const AssetPart& part : *info->parts) {
            Json entry = Json::object();
            entry["part"] = part.name;
            entry["hidden"] = std::ranges::find(asset.hiddenParts, part.name) != asset.hiddenParts.end();
            entry["materials"] = part.materials;
            entry["in_asset"] = true;
            parts.push_back(std::move(entry));
            seenParts.push_back(part.name);
        }
    }
    for (const std::string& hidden : asset.hiddenParts) {
        if (std::ranges::find(seenParts, hidden) == seenParts.end()) {
            Json entry = Json::object();
            entry["part"] = hidden;
            entry["hidden"] = true;
            entry["materials"] = Json::array();
            entry["in_asset"] = partsKnown ? Json(false) : Json(nullptr);
            parts.push_back(std::move(entry));
        }
    }
    Json out = Json::object();
    out["stair"] = stair.id;
    out["asset"] = asset.id;
    out["parts_known"] = partsKnown;
    out["slots"] = std::move(slots);
    out["parts"] = std::move(parts);
    out["customised"] = !asset.materials.empty() || !asset.hiddenParts.empty();
    return out;
}

// The answer of a look command: the look as it is now, with the look problems as warnings.
Answer lookAnswer(const std::string& command, const Document& document, const Id& id, const AssetInfo* info) {
    Answer failed;
    const Floor* floor = nullptr;
    const Stair* stair = nullptr;
    if (!locateAssetStair(command, document.plan(), id, floor, stair, failed)) {
        return failed;
    }
    Answer answer = success(command, lookEntry(*stair, info));
    if (info != nullptr) {
        for (const BuildProblem& problem : stairAssetProblems(*floor, *stair, *info)) {
            answer.warnings.push_back({problem.code, problem.message});
        }
    }
    return answer;
}

// Shows the slots and parts of a stair's asset with what is set on them, or takes every setting off with --reset.
Answer stairLook(const RunContext& context, const LookOptions& options) {
    const std::string command = "stair look";
    if (options.reset) {
        return editProject(command, context, options.project, [&](Document& document) {
            Answer failed;
            const Floor* floor = nullptr;
            const Stair* stair = nullptr;
            if (!locateAssetStair(command, document.plan(), options.id, floor, stair, failed)) {
                return failed;
            }
            const std::string assetId = stair->asset->id;
            if (!runCommand(command, document, std::make_unique<ResetStairLookCommand>(options.id), failed)) {
                return failed;
            }
            AssetInfo info;
            Answer unused;
            const bool known = readAssetInfoFor(command, context, options.library, assetId, info, unused);
            return lookAnswer(command, document, options.id, known ? &info : nullptr);
        });
    }
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Floor* floor = nullptr;
    const Stair* stair = nullptr;
    if (!locateAssetStair(command, document.plan(), options.id, floor, stair, failed)) {
        return failed;
    }
    AssetInfo info;
    if (!readAssetInfoFor(command, context, options.library, stair->asset->id, info, failed)) {
        return failed;
    }
    return lookAnswer(command, document, options.id, &info);
}

// Puts a library material on one slot of a stair's asset, or takes it off with none.
Answer stairMaterial(const RunContext& context, const MaterialOptions& options) {
    const std::string command = "stair material";
    const bool clear = options.material == "none";
    Answer invalid;
    if (!clear && !checkIdArgument(command, options.material, invalid)) {
        return invalid;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = nullptr;
        const Stair* stair = nullptr;
        if (!locateAssetStair(command, document.plan(), options.id, floor, stair, failed)) {
            return failed;
        }
        AssetInfo info;
        if (!readAssetInfoFor(command, context, options.library, stair->asset->id, info, failed)) {
            return failed;
        }
        const bool held = !slotMaterialJson(*stair->asset, options.slot).is_null();
        if (!(clear && held)) {
            const Status slot = checkItemSlot(info, options.slot);
            if (!slot.ok()) {
                return failure(command, slot);
            }
        }
        std::optional<std::string> material;
        if (!clear) {
            OpenedMaterialCatalog materials;
            if (!openMaterialCatalog(command, context, options.library, materials, failed)) {
                return failed;
            }
            const MaterialForUse usable = materialForUse(*materials.catalog, options.material);
            if (!usable.status.ok()) {
                return failure(command, usable.status);
            }
            material = options.material;
        }
        if (!runCommand(command, document,
                        std::make_unique<SetStairSlotMaterialCommand>(options.id, options.slot, material), failed)) {
            return failed;
        }
        return lookAnswer(command, document, options.id, &info);
    });
}

// Hides one part of a stair's asset, or shows it again with --show.
Answer stairHide(const RunContext& context, const HideOptions& options) {
    const std::string command = "stair hide";
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = nullptr;
        const Stair* stair = nullptr;
        if (!locateAssetStair(command, document.plan(), options.id, floor, stair, failed)) {
            return failed;
        }
        AssetInfo info;
        if (!readAssetInfoFor(command, context, options.library, stair->asset->id, info, failed)) {
            return failed;
        }
        const auto& hiddenParts = stair->asset->hiddenParts;
        const bool hiddenNow = std::ranges::find(hiddenParts, options.part) != hiddenParts.end();
        if (!(options.show && hiddenNow)) {
            const Status part = checkItemPart(info, options.part);
            if (!part.ok()) {
                return failure(command, part);
            }
        }
        if (!runCommand(command, document,
                        std::make_unique<SetStairPartHiddenCommand>(options.id, options.part, !options.show),
                        failed)) {
            return failed;
        }
        return lookAnswer(command, document, options.id, &info);
    });
}

// Removes a stair.
Answer stairRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "stair remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveStairCommand>(options.id); },
        [&](const Plan&, const RemoveStairCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the stairs of one floor or of every floor.
Answer stairList(const RunContext& context, const ListOptions& options) {
    const std::string command = "stair list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json stairs = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Stair& stair : floor.stairs) {
            stairs.push_back(stairEntry(document.project(), floor, stair));
        }
    }
    Json result = Json::object();
    result["stairs"] = std::move(stairs);
    return success(command, std::move(result));
}

// Lists the stair types.
Answer stairTypes() {
    Json types = Json::array();
    for (const StairType* type : allStairTypes()) {
        Json item = Json::object();
        item["id"] = std::string(type->id());
        item["name"] = std::string(type->name());
        item["uses_turn"] = type->usesTurn();
        types.push_back(std::move(item));
    }
    Json result = Json::object();
    result["types"] = std::move(types);
    return success("stair types", std::move(result));
}

// The options stair add and stair set share.
void addEditOptions(CLI::App& sub, EditOptions& options) {
    addProjectOption(sub, options.project);
    addLibraryOption(sub, options.library);
    sub.add_option("--type", options.type, "Stair type. See stair types. Default: straight.")->type_name("id");
    sub.add_option("--rot", options.rotation, "Direction of the climb in degrees, clockwise, 0 is down the plan.")
        ->type_name("degrees");
    sub.add_option("--width", options.width, "Width of the stair in metres.")->type_name("metres");
    sub.add_option("--turn", options.turn, "Which way an L, U or spiral stair turns.")
        ->type_name("left|right")
        ->check(CLI::IsMember({"left", "right"}));
    sub.add_option("--material", options.material, "Material id for the steps, or none.")->type_name("id");
    sub.add_option("--rise", options.rise,
                   "Climb this many metres from the floor, for outside steps or a ramp, or none to climb to the "
                   "floor above.")
        ->type_name("metres|none");
    sub.add_option("--cheeks", options.cheeks, "Solid side walls along a straight flight.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--railing", options.railing, "Build the stair's railings.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--to-floor", options.toFloor,
                   "Run this stair up to this floor, with a lined up flight on every floor in between, or none to "
                   "reach the next floor only.")
        ->type_name("id|none");
    sub.add_option("--landing-start", options.landingStart,
                   "Depth of a flat landing before the first step, from 0.6 to 3 metres, or none.")
        ->type_name("metres|none");
    sub.add_option("--landing-end", options.landingEnd,
                   "Depth of a flat landing after the last step, at the level reached, from 0.6 to 3 metres, or "
                   "none.")
        ->type_name("metres|none");
    sub.add_flag("--down", options.down,
                 "Mark the stair down: it stands on the floor below and climbs to this floor. Not with --rise or --to-floor.");
    sub.add_flag("--up", options.up, "Mark a stair that goes down as an ordinary stair again. For stair set.");
    sub.add_option("--asset", options.asset,
                   "Build the stair from this catalog asset instead of its steps, or none to build the steps again. "
                   "The stair type says what kind of stair the asset is.")
        ->type_name("id|none");
    sub.add_option("--asset-top", options.assetTop,
                   "Height of the asset's top step above its bottom, when the guess is wrong.")
        ->type_name("metres");
}

}

std::vector<CommandSpec> stairCommands() {
    CommandSpec add;
    add.words = {"stair", "add"};
    add.description = "Add a stair or ramp to a floor. It climbs to the next floor, or with --rise it climbs that height, as outside steps or a ramp.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("--floor", options->floor, "Floor the stair starts on. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--x", options->x, "Position of the bottom step's front edge, metres.")
            ->type_name("metres")
            ->required();
        sub.add_option("--y", options->y, "Position of the bottom step's front edge, metres.")
            ->type_name("metres")
            ->required();
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return stairAdd(context, *options); };
    };
    CommandSpec set;
    set.words = {"stair", "set"};
    set.description = "Change the position, type, width, turn, material, rise, cheeks, railing, floors reached, landings or asset of a stair.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("id", options->id, "Stair id.")->type_name("id")->required();
        sub.add_option("--x", options->x, "Position of the bottom step's front edge, metres.")->type_name("metres");
        sub.add_option("--y", options->y, "Position of the bottom step's front edge, metres.")->type_name("metres");
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return stairSet(context, *options); };
    };
    CommandSpec remove;
    remove.words = {"stair", "remove"};
    remove.description = "Remove a stair.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Stair id.")->type_name("id")->required();
        return [options](const RunContext& context) { return stairRemove(context, *options); };
    };
    CommandSpec list;
    list.words = {"stair", "list"};
    list.description = "List the stairs with their steps, footprint and problems.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the stairs of this floor.")->type_name("id");
        return [options](const RunContext& context) { return stairList(context, *options); };
    };
    CommandSpec types;
    types.words = {"stair", "types"};
    types.description = "List the stair types.";
    types.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return stairTypes(); };
    };

    CommandSpec look;
    look.words = {"stair", "look"};
    look.description =
        "Show the material slots and parts of a stair built from an asset with what is set on them, or take every "
        "setting off.";
    look.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LookOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Stair id.")->type_name("id")->required();
        sub.add_flag("--reset", options->reset, "Take every material and every hidden part off the stair.");
        return [options](const RunContext& context) { return stairLook(context, *options); };
    };
    CommandSpec material;
    material.words = {"stair", "material"};
    material.description = "Put a library material on one material slot of a stair's asset, or take it off.";
    material.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<MaterialOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Stair id.")->type_name("id")->required();
        sub.add_option("--slot", options->slot, "Name of a material slot of the asset. stair look lists them.")
            ->type_name("name")
            ->required();
        sub.add_option("--material", options->material, "Material id, or none to show the asset's own material.")
            ->type_name("id|none")
            ->required();
        return [options](const RunContext& context) { return stairMaterial(context, *options); };
    };
    CommandSpec hide;
    hide.words = {"stair", "hide"};
    hide.description = "Hide one part of a stair's asset, or show it again with --show.";
    hide.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<HideOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Stair id.")->type_name("id")->required();
        sub.add_option("--part", options->part, "Name of a part of the asset. stair look lists them.")
            ->type_name("name")
            ->required();
        sub.add_flag("--show", options->show, "Show the part again instead of hiding it.");
        return [options](const RunContext& context) { return stairHide(context, *options); };
    };

    return {add, set, remove, list, types, look, material, hide};
}

}
