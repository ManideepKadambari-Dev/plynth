#include "plynth/core/EngineLibrary.h"

#include "../Fnv.h"

#include "plynth/core/ProjectFiles.h"

#include <cstdio>

namespace plynth {

// Gives "" for the plain asset, otherwise 6 hex digits of the variant's content.
std::string libraryVariantName(const LibraryAssetVariant& variant)
{
    if (variant.hiddenParts.empty() && variant.materials.empty()) return {};
    std::string text = "hidden";
    for (const std::string& part : variant.hiddenParts) text += "|" + part;
    text += "|materials";
    for (const auto& [slot, material] : variant.materials) text += "|" + slot + "=" + material;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(detail::fnv1a(text)));
    return std::string(out, 6);
}

// Gives the manifest in its file form.
Json libraryManifestToJson(const std::vector<LibraryExport>& exports, const std::vector<LibraryTexture>& textures)
{
    Json assets = Json::array();
    Json materials = Json::array();
    for (const LibraryExport& e : exports) {
        if (e.kind == LibraryEntryKind::Asset) {
            Json meshes = Json::array();
            for (std::size_t i = 0; i < e.meshes.size(); ++i) {
                meshes.push_back(Json{{"name", e.meshes[i]},
                                      {"translucent", i < e.translucent.size() && e.translucent[i]},
                                      {"triangles", i < e.triangles.size() ? e.triangles[i] : 0LL}});
            }
            assets.push_back(Json{{"id", e.id},
                                  {"key", e.key},
                                  {"variant", e.variant},
                                  {"folder", pathToUtf8(e.folder)},
                                  {"mesh_file", e.meshFile},
                                  {"meshes", std::move(meshes)},
                                  {"materials_file", e.materialsFile}});
        } else {
            materials.push_back(Json{{"id", e.id}, {"key", e.key}, {"folder", pathToUtf8(e.folder)}, {"materials_file", e.materialsFile}});
        }
    }
    Json list = Json::array();
    for (const LibraryTexture& t : textures) {
        list.push_back(Json{{"hash", t.hash},
                            {"file", pathToUtf8(t.file)},
                            {"role", t.role},
                            {"colour_space", t.colourSpace},
                            {"bits", t.bits},
                            {"width", t.width},
                            {"height", t.height}});
    }
    Json json = Json::object();
    json["format"] = std::string(kLibraryManifestFormat);
    json["version"] = kLibraryManifestVersion;
    json["assets"] = std::move(assets);
    json["materials"] = std::move(materials);
    json["textures"] = std::move(list);
    return json;
}

}
