#include "plynth/core/catalog/LampReport.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace plynth {

namespace {

// Rounds a length to a tenth of a millimetre, so answers stay short and the same on every machine.
double rounded(double value)
{
    return std::round(value * 10000.0) / 10000.0;
}

// Three numbers as a JSON list, rounded.
Json triple(const std::array<double, 3>& values)
{
    return Json::array({rounded(values[0]), rounded(values[1]), rounded(values[2])});
}

// The bulb slots of all the lights, each once, sorted.
std::vector<std::string> allBulbSlots(const std::vector<AssetLight>& lights)
{
    std::set<std::string> slots;
    for (const AssetLight& light : lights) slots.insert(light.bulbSlots.begin(), light.bulbSlots.end());
    return {slots.begin(), slots.end()};
}

// The command that turns an asset by quarter turns, naming only the axes it turns about.
std::string orientCommand(std::string_view assetId, const QuarterTurns& turns)
{
    std::string text = "plynth assets orient " + std::string(assetId);
    const char* flags[3] = {" --x ", " --y ", " --z "};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (turns[axis] != 0) text += flags[axis] + std::to_string(turns[axis]);
    }
    return text;
}

// The problems of the mount check's result, and a note when it proposes a turn it is not sure of.
void mountProblems(std::string_view assetId, const std::optional<AssetMount>& mount, std::vector<LampProblem>& out,
                   std::vector<LampProblem>& notes)
{
    if (!mount) {
        out.push_back({"not_checked", "The mount check has not run on this asset."});
        return;
    }
    if (!mount->face) {
        out.push_back({"no_mount", "The mount check found no face the lamp is fixed by."});
        return;
    }
    if (mountNeedsTurn(*mount)) {
        const std::optional<MountFace> expected = expectedMountFace(mount->kind);
        out.push_back({"needs_turn", "The lamp is fixed by its " + std::string(mountFaceName(*mount->face)) + ", but a " +
                                         std::string(mountKindName(mount->kind)) + " lamp is fixed by its " +
                                         std::string(mountFaceName(*expected)) + ". Turn it with " +
                                         orientCommand(assetId, mount->turns) + "."});
    } else if (mountUnsure(*mount)) {
        const int percent = static_cast<int>(mount->confidence * 100.0 + 0.5);
        notes.push_back({"mount_unsure", "The mount check thinks the lamp may be fixed by its " +
                                             std::string(mountFaceName(*mount->face)) + ", but it is only " +
                                             std::to_string(percent) + "% sure. If that is right, turn it with " +
                                             orientCommand(assetId, mount->turns) + "."});
    }
}

// The problems of the lights and their bulbs.
void lightProblems(const std::vector<AssetLight>& lights, const std::optional<std::vector<AssetMaterialPieces>>& pieces,
                   std::size_t bulbCount, std::vector<LampProblem>& out)
{
    if (lights.empty()) {
        out.push_back({"no_light", "The lamp carries no light."});
        return;
    }
    const bool slotted = std::any_of(lights.begin(), lights.end(), [](const AssetLight& l) { return !l.bulbSlots.empty(); });
    if (!slotted) return;
    if (!pieces) {
        out.push_back({"not_measured", "The pieces of the lamp's materials were never measured, so its bulbs are not known. "
                                       "Refresh the asset."});
        return;
    }
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const AssetLight& light = lights[i];
        if (light.bulbSlots.empty()) continue;
        const std::string name = "Light " + std::to_string(i + 1);
        const std::vector<AssetPiece> own = bulbPieces(*pieces, light.bulbSlots);
        if (own.empty()) {
            out.push_back({"no_bulb", name + " has bulb slots with no piece in the model."});
            continue;
        }
        const bool inside = std::any_of(own.begin(), own.end(), [&](const AssetPiece& p) { return pointInPiece(light.offset, p); });
        if (!inside) out.push_back({"light_outside_bulb", name + " sits outside every bulb piece of its slots."});
    }
    if (lights.size() < bulbCount) {
        out.push_back({"too_few_lights", "The lamp has " + std::to_string(bulbCount) + " bulbs but " +
                                             std::to_string(lights.size()) + (lights.size() == 1 ? " light." : " lights.")});
    }
}

}

// Says whether a point lies in a piece's box, with the tolerance.
bool pointInPiece(const std::array<double, 3>& point, const AssetPiece& piece)
{
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (std::abs(point[axis] - piece.centre[axis]) > piece.size[axis] / 2.0 + kBulbInsideTolerance) return false;
    }
    return true;
}

// The name of the shape a light shines from.
std::string lampLightShape(const AssetLight& light)
{
    if (light.type == "point" && light.length > 0.0) return "tube";
    return light.type;
}

// Works out what is right and wrong with a lamp.
LampReport lampReport(std::string_view assetId, const std::optional<AssetMount>& mount, const std::vector<AssetLight>& lights,
                      const std::optional<std::vector<AssetMaterialPieces>>& pieces)
{
    LampReport report;
    report.assetId = std::string(assetId);
    report.mount = mount;
    report.lights = lights;
    const std::vector<std::string> slots = allBulbSlots(lights);
    if (pieces && !slots.empty()) report.bulbs = bulbPieces(*pieces, slots);
    mountProblems(assetId, mount, report.problems, report.notes);
    lightProblems(lights, pieces, report.bulbs.size(), report.problems);
    return report;
}

// The report from an asset's info.json.
LampReport lampReportOf(const AssetInfo& info)
{
    return lampReport(info.id, info.mount, info.lights, info.pieces);
}

// Says whether an asset is a lamp.
bool isLampAsset(const AssetInfo& info)
{
    return !info.lights.empty() ||
           std::find(info.categories.begin(), info.categories.end(), kLampCategory) != info.categories.end();
}

// The answer form of a report.
Json lampReportToJson(const LampReport& report)
{
    Json json = Json::object();
    json["asset"] = report.assetId;
    json["ok"] = report.problems.empty();
    json["mount"] = report.mount ? mountToJson(*report.mount) : Json(nullptr);
    Json bulbs = Json::array();
    for (const AssetPiece& piece : report.bulbs) {
        bulbs.push_back(Json{{"centre", triple(piece.centre)}, {"size", triple(piece.size)}});
    }
    json["bulbs"] = std::move(bulbs);
    Json lights = Json::array();
    for (const AssetLight& light : report.lights) {
        Json entry = Json::object();
        entry["shape"] = lampLightShape(light);
        entry["type"] = light.type;
        entry["offset"] = triple(light.offset);
        entry["facing"] = triple(light.facing);
        entry["radius"] = rounded(light.radius);
        entry["length"] = rounded(light.length);
        if (light.type == "rect") {
            entry["width"] = rounded(light.width);
            entry["height"] = rounded(light.height);
        }
        entry["power"] = light.power;
        entry["bulb_slots"] = light.bulbSlots;
        lights.push_back(std::move(entry));
    }
    json["lights"] = std::move(lights);
    Json problems = Json::array();
    for (const LampProblem& problem : report.problems) {
        problems.push_back(Json{{"code", problem.code}, {"message", problem.message}});
    }
    json["problems"] = std::move(problems);
    Json notes = Json::array();
    for (const LampProblem& note : report.notes) {
        notes.push_back(Json{{"code", note.code}, {"message", note.message}});
    }
    json["notes"] = std::move(notes);
    return json;
}

}
