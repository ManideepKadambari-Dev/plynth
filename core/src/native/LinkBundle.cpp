#include "plynth/core/native/LinkBundle.h"

#include "../FileIo.h"
#include "GlbInternal.h"

#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/LibraryGlb.h"
#include "plynth/core/native/NativeFarBake.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Letters, digits and underscores only, as the engine asset name wants it.
std::string assetName(const std::string& text)
{
    std::string out;
    for (const char c : text) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        out.push_back(plain ? c : '_');
    }
    return out.empty() ? std::string("Mesh") : out;
}

// "chair_oak" gives "ChairOak": the folder name of a library asset in the engine's shared library.
std::string pascalName(const std::string& text)
{
    std::string out;
    bool upper = true;
    for (const char c : text) {
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            upper = true;
            continue;
        }
        out.push_back(upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        upper = false;
    }
    return out.empty() ? std::string("Asset") : out;
}

// The size of a file, or zero.
std::uintmax_t sizeOf(const fs::path& file)
{
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(file, ec);
    return ec ? 0 : size;
}

}

LinkBundleMade makeLinkBundle(const NativeScene& scene, const fs::path& folder, const LibraryPaths* library,
                              const std::vector<std::string>& sentHashes, const LinkBundleSettings& settings)
{
    LinkBundleMade made;
    LinkBundle& bundle = made.bundle;
    bundle.building = scene.building;
    bundle.assemblyFile = scene.building + std::string(kExportAssemblySuffix);
    bundle.settings = settings;
    const std::set<std::string> sent(sentHashes.begin(), sentHashes.end());

    std::error_code ec;
    fs::create_directories(folder / pathFromUtf8(kLinkMeshesFolder), ec);
    if (ec) {
        made.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder / pathFromUtf8(kLinkMeshesFolder)) + " could not be made.");
        return made;
    }

    // Which meshes are shared library meshes.
    std::map<std::size_t, NativeLibrarySource> libraryOf;
    if (library) {
        for (const NativeInstance& inst : scene.instances) {
            if (inst.library && libraryOf.count(inst.mesh) == 0) libraryOf[inst.mesh] = *inst.library;
        }
    }
    std::set<std::string> libraryHashes;
    for (const auto& [mesh, source] : libraryOf) {
        if (mesh < scene.meshes.size()) libraryHashes.insert(scene.meshes[mesh].hash);
    }
    const ExportAssembly assembly = nativeSceneToAssembly(scene, [&](const NativeMesh& m) {
        return std::string(libraryHashes.count(m.hash) != 0 ? "Library/" : std::string(kLinkMeshesFolder) + "/") + m.hash + ".glb";
    });
    std::map<std::string, const AssemblyMesh*> assemblyByHash;
    for (const AssemblyMesh& m : assembly.meshes) assemblyByHash[m.hash] = &m;

    // Meshes with the same content, such as a floor and a ceiling kit piece of one size, share one file named by the
    // hash. The file is written once and every entry takes its streams, since a second write under another name
    // moves the streams and leaves the first entry pointing at the wrong bytes.
    struct MeshFile {
        GlbMeshFile made;
        bool kept = false;
    };
    std::vector<MeshFile> files(scene.meshes.size());
    std::map<std::pair<bool, std::string>, std::vector<std::size_t>> sameHash;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) sameHash[{libraryOf.count(i) != 0, scene.meshes[i].hash}].push_back(i);
    std::vector<const std::vector<std::size_t>*> jobs;
    for (const auto& entry : sameHash) jobs.push_back(&entry.second);
    // The files are independent, so they are made side by side. A file that is there already with the right size is not
    // put together again, only its streams are worked out.
    tbb::parallel_for(std::size_t(0), jobs.size(), [&](std::size_t j) {
        for (const std::size_t i : *jobs[j]) {
            const NativeMesh& mesh = scene.meshes[i];
            if (libraryOf.count(i) != 0) {
                files[i].made = libraryMeshFile(*library, mesh);
                continue;
            }
            const fs::path file = folder / pathFromUtf8(kLinkMeshesFolder) / (mesh.hash + ".glb");
            std::uint64_t size = 0;
            files[i].made = glbi::planMeshGlb(mesh, size);
            if (!files[i].made.status.ok()) return;
            files[i].kept = size != 0 && sizeOf(file) == size;
            if (!files[i].kept) files[i].made = writeMeshGlb(mesh, file);
            return;
        }
    });
    std::map<std::string, std::vector<GlbStream>> writtenStreams;
    std::set<std::string> usedIds;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        const NativeMesh& mesh = scene.meshes[i];
        LinkBundleMesh out;
        out.hash = mesh.hash;
        const auto found = assemblyByHash.find(mesh.hash);
        if (found != assemblyByHash.end()) {
            out.id = found->second->id;
            out.asset = assetName(found->second->asset);
            // Every building mesh is built flat into the building's Meshes folder, as the import steps expect.
            out.folder = std::string(kLinkMeshesFolder);
        } else {
            out.id = "mesh_" + mesh.hash.substr(0, 12);
            out.asset = assetName(mesh.name);
            out.folder = std::string(kLinkMeshesFolder);
        }
        // The plugin answers by id, so two entries never share one.
        const std::string baseId = out.id;
        for (int n = 2; !usedIds.insert(out.id).second; ++n) out.id = baseId + "_" + std::to_string(n);
        const auto lib = libraryOf.find(i);
        if (lib != libraryOf.end()) {
            out.library = lib->second;
            // The plugin builds a library mesh at <library root>/Assets/<AssetPascal>/<name>, where the library steps look.
            out.folder = "Assets/" + pascalName(lib->second.asset);
            const GlbMeshFile& cached = files[i].made;
            if (!cached.status.ok()) {
                made.status = cached.status;
                return made;
            }
            out.file = library->root / pathFromUtf8(kLibraryGlbCacheFolder) / (mesh.hash + ".glb");
            out.streams = cached.streams;
        } else if (const auto shared = writtenStreams.find(mesh.hash); shared != writtenStreams.end()) {
            out.file = fs::path(std::string(kLinkMeshesFolder)) / (mesh.hash + ".glb");
            out.streams = shared->second;
        } else {
            const fs::path relative = fs::path(std::string(kLinkMeshesFolder)) / (mesh.hash + ".glb");
            GlbMeshFile& planned = files[i].made;
            if (!planned.status.ok()) {
                made.status = planned.status;
                return made;
            }
            ++(files[i].kept ? made.kept : made.written);
            out.file = relative;
            out.streams = std::move(planned.streams);
            writtenStreams[mesh.hash] = out.streams;
        }
        for (const NativeSubmesh& sub : mesh.submeshes) {
            out.slots.push_back(sub.slot.empty() ? std::string("default") : sub.slot);
            out.submeshes.emplace_back(sub.firstIndex, sub.indexCount);
        }
        if (out.slots.empty()) {
            out.slots.push_back("default");
            out.submeshes.emplace_back(0u, static_cast<std::uint32_t>(mesh.indices.size()));
        }
        out.vertices = static_cast<long long>(mesh.positions.size());
        out.triangles = meshTriangles(mesh);
        out.translucent = mesh.translucent;
        out.collision = mesh.collision;
        out.lods = static_cast<int>(std::min<std::size_t>(mesh.lods.size(), 9));
        out.changed = sent.count(mesh.hash) == 0;
        bundle.meshes.push_back(std::move(out));
    }

    const std::string materialsFile = scene.building + std::string(kExportMaterialsSuffix);
    std::set<std::string> textureHashes;
    for (const NativeMaterial& m : scene.materials) {
        // The far version's pictures and material are the engine side's own work (steps/far_proxy.py).
        if (m.key == farMaterialKey(scene.building)) continue;
        LinkBundleMaterial out;
        out.key = m.key;
        out.hash = m.hash;
        out.changed = sent.count(m.hash) == 0;
        out.materialsFile = materialsFile;
        for (const LibraryTexture& t : m.textures) {
            out.textures.push_back(t.hash);
            if (!textureHashes.insert(t.hash).second) continue;
            LibraryTexture copy = t;
            if (copy.width < 1 || copy.height < 1) {
                const glbi::ImageFacts facts = glbi::imageFactsOf(copy.file);
                copy.width = std::max(facts.width, 1);
                copy.height = std::max(facts.height, 1);
                copy.bits = facts.bits;
            }
            if (copy.bits != 8 && copy.bits != 16) copy.bits = 8;
            bundle.textures.push_back(std::move(copy));
        }
        bundle.materials.push_back(std::move(out));
    }
    return made;
}

Json linkBundleToJson(const LinkBundle& bundle)
{
    Json json = Json::object();
    json["format"] = std::string(kLinkBundleFormat);
    json["version"] = kLinkBundleVersion;
    json["building"] = bundle.building;
    json["assembly_file"] = bundle.assemblyFile;
    json["to_unreal"] = Json{{"axis", Json::array({0, 2, 1})}, {"sign", Json::array({1, 1, 1})}, {"scale", 100}};
    const LinkBundleSettings& s = bundle.settings;
    json["settings"] = Json{{"nanite", s.nanite},
                            {"keep_triangle_percent", 1},
                            {"trim_relative_error", 0},
                            {"lightmap_uvs", s.lightmapUvs},
                            {"distance_fields", s.distanceFields},
                            {"build_in_parallel", s.buildInParallel},
                            {"batch_megabytes", s.batchMegabytes},
                            {"content_root", s.contentRoot}};
    Json meshes = Json::array();
    for (const LinkBundleMesh& m : bundle.meshes) {
        Json streams = Json::array();
        for (const GlbStream& st : m.streams) {
            streams.push_back(Json{{"name", st.name}, {"offset", st.offset}, {"length", st.length}, {"count", st.count}, {"type", st.type}});
        }
        Json submeshes = Json::array();
        for (const auto& [first, count] : m.submeshes) submeshes.push_back(Json::array({first, count}));
        Json mesh = Json::object();
        mesh["id"] = m.id;
        mesh["hash"] = m.hash;
        mesh["asset"] = m.asset;
        mesh["folder"] = m.folder;
        mesh["file"] = pathToUtf8(m.file);
        mesh["streams"] = std::move(streams);
        mesh["slots"] = m.slots;
        mesh["submeshes"] = std::move(submeshes);
        mesh["vertices"] = m.vertices;
        mesh["triangles"] = m.triangles;
        mesh["translucent"] = m.translucent;
        mesh["collision"] = std::string(assemblyCollisionName(m.collision));
        mesh["lods"] = m.lods;
        if (m.library) mesh["library"] = Json{{"asset", m.library->asset}, {"variant", m.library->variant}, {"key", m.library->key}};
        mesh["changed"] = m.changed;
        meshes.push_back(std::move(mesh));
    }
    json["meshes"] = std::move(meshes);
    Json materials = Json::array();
    for (const LinkBundleMaterial& m : bundle.materials) {
        materials.push_back(Json{{"key", m.key}, {"hash", m.hash}, {"changed", m.changed}, {"textures", m.textures}, {"materials_file", m.materialsFile}});
    }
    json["materials"] = std::move(materials);
    Json textures = Json::array();
    for (const LibraryTexture& t : bundle.textures) {
        textures.push_back(Json{{"hash", t.hash},
                                {"file", pathToUtf8(t.file)},
                                {"role", t.role},
                                {"colour_space", t.colourSpace},
                                {"bits", t.bits},
                                {"width", t.width},
                                {"height", t.height}});
    }
    json["textures"] = std::move(textures);
    Json steps = Json::array();
    for (const BuildStepTime& st : bundle.steps) steps.push_back(Json{{"step", st.step}, {"ms", st.ms}});
    json["steps"] = std::move(steps);
    return json;
}

Status writeLinkBundle(const fs::path& file, const LinkBundle& bundle)
{
    const std::string text = linkBundleToJson(bundle).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (const Status written = fileio::writeAtomic(file, text); !written.ok()) {
        return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    }
    return {};
}

LinkResult readLinkResult(const fs::path& file)
{
    LinkResult result;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::error_code ec;
        result.status = fail(fs::exists(file, ec) ? ErrorCode::CannotRead : ErrorCode::NotFound, "The link result " + pathToUtf8(file) + " could not be read.");
        return result;
    }
    std::ostringstream text;
    text << in.rdbuf();
    const Json json = Json::parse(text.str(), nullptr, false);
    const auto bad = [&](const std::string& where) {
        LinkResult failed;
        failed.status = fail(ErrorCode::BadFile, "The link result breaks the form at " + where + ".", where);
        return failed;
    };
    if (!json.is_object()) return bad("");
    if (json.value("format", std::string()) != "plynth-link-result") return bad("/format");
    if (json.value("version", 0) != 1) return bad("/version");
    if (!json.contains("ok") || !json["ok"].is_boolean()) return bad("/ok");
    result.ok = json["ok"].get<bool>();
    if (!json.contains("engine_version") || !json["engine_version"].is_string()) return bad("/engine_version");
    result.engineVersion = json["engine_version"].get<std::string>();
    if (!json.contains("peak_bytes") || !json["peak_bytes"].is_number_integer() || json["peak_bytes"].get<long long>() < 0) return bad("/peak_bytes");
    result.peakBytes = json["peak_bytes"].get<long long>();
    if (!json.contains("steps") || !json["steps"].is_array()) return bad("/steps");
    for (std::size_t i = 0; i < json["steps"].size(); ++i) {
        const Json& s = json["steps"][i];
        if (!s.is_object() || !s.contains("step") || !s["step"].is_string() || !s.contains("ms") || !s["ms"].is_number_integer()) {
            return bad("/steps/" + std::to_string(i));
        }
        result.steps.push_back(BuildStepTime{s["step"].get<std::string>(), s["ms"].get<long long>()});
    }
    if (!json.contains("meshes") || !json["meshes"].is_array()) return bad("/meshes");
    for (std::size_t i = 0; i < json["meshes"].size(); ++i) {
        const Json& m = json["meshes"][i];
        const std::string where = "/meshes/" + std::to_string(i);
        if (!m.is_object() || !m.contains("id") || !m["id"].is_string() || !m.contains("state") || !m["state"].is_string() || !m.contains("ms") ||
            !m["ms"].is_number_integer()) {
            return bad(where);
        }
        LinkResultMesh mesh;
        mesh.id = m["id"].get<std::string>();
        mesh.state = m["state"].get<std::string>();
        if (mesh.state != "built" && mesh.state != "cached" && mesh.state != "failed") return bad(where + "/state");
        mesh.message = m.value("message", std::string());
        mesh.ms = m["ms"].get<long long>();
        result.meshes.push_back(std::move(mesh));
    }
    return result;
}

}
