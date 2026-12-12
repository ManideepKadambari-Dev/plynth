#include "DetectSymbols.h"

#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/catalog/SymbolAssets.h>
#include <plynth/core/commands/SymbolCommands.h>
#include <plynth/core/detection/Detection.h>
#include <plynth/core/detection/GrayImage.h>
#include <plynth/core/detection/PlanSymbols.h>

#include <plynth/core/ProjectLock.h>

#include <algorithm>
#include <optional>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

// Rounds to a number of decimals, which hides the small error of the arithmetic in the answer.
double rounded(double value, double scale) {
    return std::round(value * scale) / scale;
}

// The words for a proposal state.
const char* stateName(ProposalState state) {
    switch (state) {
    case ProposalState::New:
        return "new";
    case ProposalState::Existing:
        return "existing";
    case ProposalState::Overlaps:
        return "overlaps";
    }
    return "new";
}

// The id a proposal is given in the list: f1, r1 or s1 for the first of each kind.
std::string proposalId(char letter, std::size_t index) {
    return std::string(1, letter) + std::to_string(index + 1);
}

// Splits "f2" into its letter and position. False when the text is not an id of this form.
bool parseId(const std::string& text, char& letter, std::size_t& index) {
    if (text.size() < 2 || text.size() > 8 || (text[0] != 'f' && text[0] != 'r' && text[0] != 's')) {
        return false;
    }
    std::size_t number = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        number = number * 10 + static_cast<std::size_t>(text[i] - '0');
    }
    if (number == 0) {
        return false;
    }
    letter = text[0];
    index = number - 1;
    return true;
}

// Checks that every id names a proposal of the result.
Status checkIds(const std::vector<std::string>& ids, const char* option, const SymbolProposals& result) {
    for (const std::string& id : ids) {
        char letter = 0;
        std::size_t index = 0;
        bool known = parseId(id, letter, index);
        if (known) {
            const std::size_t size = letter == 'f' ? result.furniture.size()
                                     : letter == 'r' ? result.railings.size()
                                                     : result.stairs.size();
            known = index < size;
        }
        if (!known) {
            return fail(ErrorCode::InvalidValue,
                        std::string(option) + " names " + id + ", which is not a proposal in the list.");
        }
    }
    return {};
}

// The proposal entry of one piece of furniture.
Json furnitureJson(const ProposedFurniture& f, std::size_t index) {
    Json item = Json::object();
    item["id"] = proposalId('f', index);
    item["kind"] = f.kind;
    item["symbol"] = f.symbol.empty() ? Json(nullptr) : Json(f.symbol);
    item["x"] = rounded(f.centre.x, 1e3);
    item["y"] = rounded(f.centre.y, 1e3);
    item["width"] = rounded(f.width, 1e3);
    item["depth"] = rounded(f.depth, 1e3);
    item["height"] = rounded(f.height, 1e3);
    item["rotation"] = rounded(f.rotation, 10.0);
    item["score"] = rounded(f.score, 1e3);
    item["asset"] = f.asset.empty() ? Json(nullptr) : Json(f.asset);
    item["state"] = stateName(f.state);
    item["accepted"] = f.accepted;
    return item;
}

// The proposal entry of one railing.
Json railingJson(const ProposedRailing& r, std::size_t index) {
    Json points = Json::array();
    double length = 0.0;
    for (std::size_t i = 0; i < r.points.size(); ++i) {
        Json p = Json::object();
        p["x"] = rounded(r.points[i].x, 1e3);
        p["y"] = rounded(r.points[i].y, 1e3);
        points.push_back(std::move(p));
        if (i > 0) {
            length += std::hypot(r.points[i].x - r.points[i - 1].x, r.points[i].y - r.points[i - 1].y);
        }
    }
    Json item = Json::object();
    item["id"] = proposalId('r', index);
    item["points"] = std::move(points);
    item["closed"] = r.closed;
    item["length"] = rounded(length, 1e2);
    item["height"] = rounded(r.height, 1e3);
    item["style"] = r.style;
    item["double_line"] = r.doubleLine;
    item["dashed"] = r.dashed;
    item["posts"] = r.posts;
    item["score"] = rounded(r.score, 1e3);
    item["state"] = stateName(r.state);
    item["accepted"] = r.accepted;
    return item;
}

// The proposal entry of one stair.
Json stairJson(const ProposedStair& s, std::size_t index) {
    Json item = Json::object();
    item["id"] = proposalId('s', index);
    item["x"] = rounded(s.start.x, 1e3);
    item["y"] = rounded(s.start.y, 1e3);
    item["rotation"] = rounded(s.rotation, 10.0);
    item["width"] = rounded(s.width, 1e3);
    item["length"] = rounded(s.length, 1e3);
    item["treads"] = s.treads;
    item["going"] = rounded(s.going, 1e3);
    item["arrow"] = s.arrow;
    item["direction_known"] = s.directionKnown;
    item["score"] = rounded(s.score, 1e3);
    item["state"] = stateName(s.state);
    item["accepted"] = s.accepted;
    return item;
}

// The counts as the answer shows them.
Json countsJson(const SymbolCounts& c) {
    Json json = Json::object();
    json["furniture"] = c.furniture;
    json["new_furniture"] = c.newFurniture;
    json["footprints"] = c.footprints;
    json["furniture_with_asset"] = c.furnitureWithAsset;
    json["railings"] = c.railings;
    json["new_railings"] = c.newRailings;
    json["stairs"] = c.stairs;
    json["new_stairs"] = c.newStairs;
    return json;
}

// The params as the answer shows them.
Json paramsJson(const SymbolParams& p) {
    Json json = Json::object();
    json["furniture"] = p.furniture;
    json["footprints"] = p.footprints;
    json["railings"] = p.railings;
    json["stairs"] = p.stairs;
    json["sensitivity"] = p.sensitivity;
    json["min_score"] = p.minScore;
    json["railing_height"] = p.railingHeight;
    return json;
}

}

// Adds the options that only detect symbols uses.
void addSymbolDetectOptions(CLI::App& sub, SymbolDetectOptions& options) {
    addLibraryOption(sub, options.library);
    sub.add_option("--min-score", options.minScore,
                   "Symbols: the lowest match from 0 to 1 that is listed. Default: 0.55.")
        ->type_name("0..1");
    sub.add_option("--kinds", options.kinds,
                   "Symbols: what to look for, any of furniture, railings, stairs. Default: all.")
        ->delimiter(',')
        ->type_name("list");
    sub.add_option("--railing-height", options.railingHeight,
                   "Symbols: the height of proposed railings in metres, 0.3 to 3. Default: 1.")
        ->type_name("metres");
    sub.add_flag("--no-footprints", options.noFootprints,
                 "Symbols: do not list closed shapes that match no furniture symbol.");
    sub.add_flag("--no-assets", options.noAssets, "Symbols: do not pick library assets for the furniture.");
    sub.add_option("--only", options.only,
                   "Symbols: with --apply, accept only these proposals, for example f1,f3,s1.")
        ->delimiter(',')
        ->type_name("ids");
    sub.add_option("--skip", options.skip, "Symbols: with --apply, leave these proposals out.")
        ->delimiter(',')
        ->type_name("ids");
    sub.add_option("--asset", options.assets,
                   "Symbols: the library asset for a piece of furniture, as f2=asset_id. Repeat for more.")
        ->type_name("id=asset");
}

// Lists the symbols and, with apply, adds the chosen ones.
Answer detectSymbolsCommand(const RunContext& context, const SymbolDetectOptions& options) {
    const std::string name = "detect symbols";

    SymbolParams params;
    if (options.minScore >= 0.0) {
        params.minScore = options.minScore;
    }
    if (options.sensitivity >= 0.0) {
        params.sensitivity = options.sensitivity;
    }
    if (options.railingHeight >= 0.0) {
        params.railingHeight = options.railingHeight;
    }
    if (!options.kinds.empty()) {
        params.furniture = params.railings = params.stairs = false;
        for (const std::string& kind : options.kinds) {
            if (kind == "furniture") {
                params.furniture = true;
            } else if (kind == "railings") {
                params.railings = true;
            } else if (kind == "stairs") {
                params.stairs = true;
            } else {
                return failure(name, fail(ErrorCode::InvalidValue,
                                          "--kinds names " + kind + ". Use furniture, railings or stairs."));
            }
        }
    }
    params.footprints = params.furniture && !options.noFootprints;
    if (const Status checked = checkSymbolParams(params); !checked.ok()) {
        return failure(name, checked);
    }
    std::map<std::string, std::string> assetChoice;
    for (const std::string& text : options.assets) {
        const std::size_t equals = text.find('=');
        char letter = 0;
        std::size_t index = 0;
        if (equals == std::string::npos || equals + 1 >= text.size() ||
            !parseId(text.substr(0, equals), letter, index) || letter != 'f') {
            return failure(name, fail(ErrorCode::InvalidValue,
                                      "--asset takes a furniture proposal and an asset, for example f2=sofa_01."));
        }
        assetChoice[text.substr(0, equals)] = text.substr(equals + 1);
    }

    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    std::optional<ProjectWriteLock> writeLock;
    if (options.apply) {
        writeLock.emplace(folder);
        if (!writeLock->status().ok()) return failure(name, writeLock->status());
    }
    Document document;
    Answer failed;
    if (!openProject(name, folder, document, failed, !options.apply)) {
        return failed;
    }
    const Floor* floor = resolveFloor(name, document.plan(), options.floor, failed);
    if (floor == nullptr) {
        return failed;
    }
    const DetectionSource source = detectionSource(document.plan(), document.folder(), floor->id);
    if (!source.status.ok()) {
        const bool noScale = source.status.code == ErrorCode::InvalidValue;
        return failure(name, noScale ? fail(ErrorCode::InvalidValue,
                                            "Set the scale first. Run 'scale from-points' or 'scale set'.")
                                     : source.status);
    }
    const GrayImageLoad loaded = loadGrayImage(source.imageFile);
    if (!loaded.status.ok()) {
        return failure(name, loaded.status);
    }
    SymbolProposals result = detectSymbols(*loaded.image, source.pixelsPerMetre, params, stopToken(context));
    if (!result.status.ok()) {
        return failure(name, result.status);
    }
    if (result.cancelled) {
        return failure(name, fail(ErrorCode::Cancelled, "Symbol detection was stopped."));
    }

    // A library is optional. Without one, furniture is listed with no asset.
    OpenedCatalog opened;
    bool haveCatalog = false;
    if (!options.noAssets || !assetChoice.empty()) {
        bool tryOpen = !options.library.empty();
        if (!tryOpen) {
            const SettingsLoad settings = loadSettings();
            if (!settings.status.ok()) {
                return failure(name, settings.status);
            }
            tryOpen = chooseLibrary(std::nullopt, settings.settings).status.ok();
        }
        if (tryOpen) {
            if (!openCatalog(name, context, options.library, opened, failed)) {
                return failed;
            }
            haveCatalog = true;
        }
    }
    if (!assetChoice.empty() && !haveCatalog) {
        return failure(name, fail(ErrorCode::NoLibrary,
                                  "--asset needs a library. Use --library or set one in the settings."));
    }
    if (haveCatalog && !options.noAssets) {
        assignSymbolAssets(*opened.catalog, result);
    }
    if (const Status ok = checkIds(options.only, "--only", result); !ok.ok()) {
        return failure(name, ok);
    }
    if (const Status ok = checkIds(options.skip, "--skip", result); !ok.ok()) {
        return failure(name, ok);
    }
    for (const auto& [id, assetId] : assetChoice) {
        char letter = 0;
        std::size_t index = 0;
        parseId(id, letter, index);
        if (index >= result.furniture.size()) {
            return failure(name, fail(ErrorCode::InvalidValue,
                                      "--asset names " + id + ", which is not a furniture proposal in the list."));
        }
        const std::optional<AssetRecord> record = opened.catalog->asset(assetId);
        if (!record) {
            return failure(name, fail(ErrorCode::NotFound, "There is no asset " + assetId + "."));
        }
        if (record->state == AssetState::Broken || !isMeasured(record->size)) {
            return failure(name, fail(ErrorCode::InvalidValue,
                                      "Asset " + assetId + " is broken or not measured, so it cannot be placed."));
        }
        ProposedFurniture& f = result.furniture[index];
        f.asset = assetId;
        f.width = record->size.width;
        f.depth = record->size.depth;
        f.height = record->size.height;
    }

    // Accepted proposals: all, unless --only names some, minus --skip.
    const std::set<std::string> chosen(options.only.begin(), options.only.end());
    const std::set<std::string> skipped(options.skip.begin(), options.skip.end());
    const auto decide = [&](const std::string& id) {
        return (chosen.empty() || chosen.count(id) > 0) && skipped.count(id) == 0;
    };
    for (std::size_t i = 0; i < result.furniture.size(); ++i) {
        result.furniture[i].accepted = decide(proposalId('f', i));
    }
    for (std::size_t i = 0; i < result.railings.size(); ++i) {
        result.railings[i].accepted = decide(proposalId('r', i));
    }
    for (std::size_t i = 0; i < result.stairs.size(); ++i) {
        result.stairs[i].accepted = decide(proposalId('s', i));
    }

    SymbolProposals shown = symbolsOnPlan(*floor, result);
    markExistingSymbols(*floor, shown);
    const SymbolCounts counts = countSymbols(shown);

    Json json = Json::object();
    json["floor"] = floor->id;
    json["pixels_per_metre"] = source.pixelsPerMetre;
    Json image = Json::object();
    image["width"] = result.imageWidth;
    image["height"] = result.imageHeight;
    json["image"] = std::move(image);
    json["params"] = paramsJson(result.params);
    json["library"] = haveCatalog && !options.noAssets;
    json["elapsed_ms"] = rounded(result.elapsedMs, 10.0);
    json["counts"] = countsJson(counts);
    Json furniture = Json::array();
    for (std::size_t i = 0; i < shown.furniture.size(); ++i) {
        furniture.push_back(furnitureJson(shown.furniture[i], i));
    }
    Json railings = Json::array();
    for (std::size_t i = 0; i < shown.railings.size(); ++i) {
        railings.push_back(railingJson(shown.railings[i], i));
    }
    Json stairs = Json::array();
    for (std::size_t i = 0; i < shown.stairs.size(); ++i) {
        stairs.push_back(stairJson(shown.stairs[i], i));
    }
    json["furniture"] = std::move(furniture);
    json["railings"] = std::move(railings);
    json["stairs"] = std::move(stairs);

    if (!options.apply) {
        return success(name, std::move(json));
    }

    // Furniture with no asset cannot be added. It is named so the user can pick one with --asset.
    Json needsAsset = Json::array();
    std::size_t addable = 0;
    for (std::size_t i = 0; i < shown.furniture.size(); ++i) {
        const ProposedFurniture& f = shown.furniture[i];
        if (f.state != ProposalState::New || !f.accepted) {
            continue;
        }
        if (f.asset.empty()) {
            needsAsset.push_back(proposalId('f', i));
        } else {
            ++addable;
        }
    }
    for (const ProposedRailing& r : shown.railings) {
        if (r.state == ProposalState::New && r.accepted) {
            ++addable;
        }
    }
    for (const ProposedStair& s : shown.stairs) {
        if (s.state == ProposalState::New && s.accepted) {
            ++addable;
        }
    }

    Json applied = Json::object();
    applied["items"] = std::vector<Id>();
    applied["railings"] = std::vector<Id>();
    applied["stairs"] = std::vector<Id>();
    applied["skipped_furniture"] = std::size_t(0);
    applied["skipped_railings"] = std::size_t(0);
    applied["skipped_stairs"] = std::size_t(0);
    applied["needs_asset"] = needsAsset;
    if (addable == 0) {
        json["applied"] = std::move(applied);
        return success(name, std::move(json));
    }
    auto command = std::make_unique<ApplySymbolsCommand>(floor->id, result);
    const ApplySymbolsCommand* raw = command.get();
    if (!runCommand(name, document, std::move(command), failed)) {
        return failed;
    }
    applied["items"] = raw->itemIds();
    applied["railings"] = raw->railingIds();
    applied["stairs"] = raw->stairIds();
    applied["skipped_furniture"] = raw->skippedFurniture();
    applied["skipped_railings"] = raw->skippedRailings();
    applied["skipped_stairs"] = raw->skippedStairs();
    json["applied"] = std::move(applied);
    SaveReport report;
    const Status saved = saveInPlace(document, &report);
    if (!saved.ok()) {
        return failure(name, saved);
    }
    Answer answer = success(name, std::move(json));
    addSaveWarnings(answer, report);
    return answer;
}

}
