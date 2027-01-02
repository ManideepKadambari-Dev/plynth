#include "plynth/core/native/NativeOpenings.h"

#include "../FileIo.h"

#include "plynth/core/Blender.h"
#include "plynth/core/ExportJob.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

constexpr std::string_view kFormat = "plynth-openings";
constexpr int kVersion = 3;

// A file stem the openings reader allows: letters, digits, underscores and dashes.
std::string safeStem(std::string_view stem)
{
    std::string out;
    for (const char c : stem) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        out.push_back(allowed ? c : '_');
    }
    return out.empty() ? std::string("Building") : out;
}

double round5(double value) { return std::round(value * 100000.0) / 100000.0; }

}

NativeOpeningsOutcome writeNativeOpenings(const NativeScene& scene, const LinkBundle& bundle, const std::filesystem::path& folder,
                                          std::string_view stem, const NativeOpeningsGlass& glass)
{
    NativeOpeningsOutcome outcome;
    Json pieces = Json::array();
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.opening || inst.mesh >= scene.meshes.size() || inst.mesh >= bundle.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const LinkBundleMesh& built = bundle.meshes[inst.mesh];
        Json slots = Json::array();
        for (const NativeSubmesh& sub : mesh.submeshes) slots.push_back(sub.slot);
        Json piece = Json{{"mesh", built.asset},
                              {"opening", inst.opening->opening},
                              {"kind", inst.opening->door ? "door" : "window"},
                              {"part", inst.opening->door ? "leaf" : "sash"},
                              {"hinge", Json::array({round5(inst.opening->hinge.x), round5(inst.opening->hinge.y), round5(inst.opening->hinge.z)})},
                              {"axis", Json::array({0.0, 0.0, 1.0})},
                              {"open_angle", std::round(inst.opening->openAngle * 1000.0) / 1000.0},
                              {"size", Json::array({round5(mesh.boundsMax.x - mesh.boundsMin.x), round5(mesh.boundsMax.y - mesh.boundsMin.y),
                                                    round5(mesh.boundsMax.z - mesh.boundsMin.z)})},
                              {"triangles", static_cast<long long>(mesh.indices.size() / 3)},
                              {"hash", mesh.hash},
                              {"slots", std::move(slots)},
                              {"collision", mesh.collision == AssemblyCollision::None ? "none" : "box"}};
        const auto still = glass.stillOf.find(inst.mesh);
        if (still != glass.stillOf.end() && still->second < bundle.meshes.size() && still->second < scene.meshes.size()) {
            const NativeMesh& copy = scene.meshes[still->second];
            piece["still"] = Json{{"mesh", bundle.meshes[still->second].asset},
                                  {"hash", copy.hash},
                                  {"slots", meshSlotNames(copy)},
                                  {"triangles", meshTriangles(copy)},
                                  {"collision", copy.collision == AssemblyCollision::None ? "none" : "box"}};
        } else if (glass.glassOnly.count(inst.mesh) != 0) {
            piece["glass_only"] = true;
        }
        pieces.push_back(std::move(piece));
    }
    if (pieces.empty() && glass.rooms.empty()) return outcome;
    std::sort(pieces.begin(), pieces.end(), [](const Json& a, const Json& b) { return a.at("mesh").get<std::string>() < b.at("mesh").get<std::string>(); });
    outcome.pieces = static_cast<int>(pieces.size());
    const std::string name = safeStem(stem);
    Json json = Json::object();
    json["format"] = std::string(kFormat);
    json["version"] = kVersion;
    json["unit"] = "m";
    json["bundle"] = true;
    json["pieces"] = std::move(pieces);
    json["rooms"] = glass.rooms;
    outcome.fileName = name + std::string(kMovingPiecesFileSuffix);
    const std::string text = json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    outcome.status = fileio::writeAtomic(folder / pathFromUtf8(outcome.fileName), text);
    if (!outcome.status.ok()) outcome.fileName.clear();
    return outcome;
}

}
