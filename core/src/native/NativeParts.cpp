#include "plynth/core/native/NativeParts.h"

#include "../FileIo.h"

#include "plynth/core/Blender.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace plynth {

namespace {

// A file stem the placements reader allows: letters, digits, underscores and dashes.
std::string safeStem(std::string_view stem)
{
    std::string out;
    for (const char c : stem) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        out.push_back(allowed ? c : '_');
    }
    return out.empty() ? std::string("Building") : out;
}

// The kind the placements file gives a library asset: the kinds the engine side knows as they are, any other as part.
std::string fileKind(const std::string& kind)
{
    static const std::set<std::string> named{"item", "dressing", "door", "window", "stair", "railing"};
    return named.count(kind) != 0 ? kind : std::string("part");
}

}

NativePartsOutcome writeNativeParts(const NativeScene& scene, const LinkBundle& bundle, const std::filesystem::path& folder,
                                    std::string_view stem)
{
    NativePartsOutcome outcome;
    struct Entry {
        std::string mesh;
        std::string kind;
        long long triangles = 0;
        long long slots = 0;
        Json placements = Json::array();
    };
    std::map<std::tuple<std::string, std::string, std::size_t>, Entry> found;
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.library || inst.mesh >= scene.meshes.size() || inst.mesh >= bundle.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        Entry& entry = found[{inst.library->asset, inst.library->variant, inst.mesh}];
        if (entry.mesh.empty()) {
            entry.mesh = bundle.meshes[inst.mesh].asset;
            entry.kind = fileKind(inst.kind);
            entry.triangles = static_cast<long long>(mesh.indices.size() / 3);
            entry.slots = static_cast<long long>(mesh.submeshes.size());
        }
        Json matrix = Json::array();
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) matrix.push_back(inst.transform[static_cast<std::size_t>(column * 4 + row)]);
        }
        entry.placements.push_back(Json{{"id", inst.id.empty() ? Json(nullptr) : Json(inst.id)}, {"group", "props"}, {"matrix", std::move(matrix)}});
        ++outcome.placements;
    }
    if (found.empty()) return outcome;
    Json meshes = Json::array();
    for (auto& [key, entry] : found) {
        meshes.push_back(Json{{"mesh", entry.mesh},
                              {"asset", std::get<0>(key)},
                              {"kind", entry.kind},
                              {"library", Json{{"asset", std::get<0>(key)}, {"variant", std::get<1>(key)}}},
                              {"mirrored", false},
                              {"slots", entry.slots},
                              {"triangles", entry.triangles},
                              {"placements", std::move(entry.placements)}});
    }
    const std::string name = safeStem(stem);
    Json json = Json::object();
    json["format"] = "plynth-export-instances";
    json["version"] = 1;
    json["building"] = name;
    json["file"] = name + "_Parts.fbx";
    json["frame"] = Json{{"units", "metres"}, {"up", "z"}};
    json["meshes"] = std::move(meshes);
    outcome.fileName = name + "_parts.json";
    const std::string text = json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    outcome.status = fileio::writeAtomic(folder / pathFromUtf8(outcome.fileName), text);
    if (!outcome.status.ok()) outcome.fileName.clear();
    return outcome;
}

}
