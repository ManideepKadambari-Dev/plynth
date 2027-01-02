#include "plynth/core/native/NativeLibrarySend.h"

#include "../FileIo.h"
#include "FileCopy.h"
#include "LighterGlb.h"
#include "SurfaceNumbers.h"

#include "plynth/core/ExportMaterials.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/LibraryGlb.h"
#include "plynth/core/native/NativeExport.h"
#include "plynth/core/native/SceneMaterials.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The library items' folder name for an id: "chair_oak" gives "ChairOak", as the engine side names its folders.
std::string pascalOf(const std::string& text)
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

// Keeps letters, digits, dots, dashes and underscores, the file names the materials file allows.
std::string fileSafe(const std::string& text)
{
    std::string out;
    for (const char c : text) {
        const bool plain = std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-';
        out.push_back(plain ? c : '_');
    }
    return out.empty() ? std::string("texture") : out;
}

// Keeps letters, digits and underscores, the form material keys and slot names must have.
std::string keySafe(const std::string& text)
{
    std::string out;
    // One character, not one byte, becomes one underscore, as the engine side names a slot.
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte >= 0x80 && byte < 0xC0) continue;
        out.push_back(byte < 0x80 && (std::isalnum(byte) || c == '_') ? c : '_');
    }
    return out.empty() ? std::string("Material") : out;
}

std::string lowered(std::string text)
{
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool isHex16(const std::string& text)
{
    return text.size() == 16 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// 16 hex digits over a text, the key of an asset the library holds no key for.
std::string textKey(const std::string& text)
{
    unsigned long long hash = 1469598103934665603ull;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", hash);
    return std::string(out, 16);
}

std::string readText(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Turns every file under a folder that is a hard link (an older version linked its textures to the library's own files)
// into a file of its own, so no write to it can reach the original.
void breakLinks(const fs::path& folder)
{
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code one;
        if (it->is_regular_file(one)) files.push_back(it->path());
    }
    // Asking for the links opens the file, so the many files of a library are asked side by side.
    std::vector<char> linked(files.size(), 0);
    tbb::parallel_for(std::size_t(0), files.size(), [&](std::size_t i) {
        std::error_code one;
        const auto links = fs::hard_link_count(files[i], one);
        linked[i] = !one && links > 1 ? 1 : 0;
    });
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (!linked[i]) continue;
        const fs::path& file = files[i];
        const fs::path copy = fs::path(file).concat(".unlinked");
        std::error_code copying;
        fs::remove(copy, copying);
        if (fs::copy_file(file, copy, fs::copy_options::none, copying) && !copying) {
            fs::last_write_time(copy, fs::last_write_time(file, copying), copying);
            fs::remove(file, copying);
            fs::rename(copy, file, copying);
        }
    }
}

struct Group {
    std::string asset;
    std::string variant;
    std::vector<const LinkBundleMesh*> meshes;
};

}

NativeLibraryOutcome writeNativeLibrary(const NativeScene& scene, const LinkBundle& bundle, const LibraryPaths& library,
                                        const fs::path& folder, std::string_view stem)
{
    NativeLibraryOutcome outcome;
    breakLinks(library.root / pathFromUtf8(kNativeLibraryCacheFolder));
    std::map<std::pair<std::string, std::string>, Group> groups;
    for (const LinkBundleMesh& mesh : bundle.meshes) {
        if (!mesh.library) continue;
        Group& group = groups[{mesh.library->asset, mesh.library->variant}];
        group.asset = mesh.library->asset;
        group.variant = mesh.library->variant;
        group.meshes.push_back(&mesh);
    }
    if (groups.empty()) return outcome;

    std::map<std::string, const NativeMesh*> sceneMeshByHash;
    for (const NativeMesh& mesh : scene.meshes) sceneMeshByHash.emplace(mesh.hash, &mesh);
    const SceneMaterials shown(scene);
    std::map<std::string, const NativeMaterial*> materialByKey;
    for (const NativeMaterial& m : scene.materials) materialByKey.emplace(m.key, &m);

    // The classes of library materials an asset shows on its slots come from the catalog.
    std::unique_ptr<MaterialCatalog> catalog;
    {
        Status opened;
        catalog = MaterialCatalog::open(library, opened);
    }

    // The instance each mesh of an asset came from, for the materials its slots show.
    std::map<std::pair<std::string, std::string>, std::map<std::string, const NativeInstance*>> placedOf;
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
        placedOf[{inst.library->asset, inst.library->variant}].emplace(scene.meshes[inst.mesh].hash, &inst);
    }

    // The textures of all assets are copied side by side once every name is known.
    struct Copy {
        fs::path from;
        fs::path to;
        std::size_t group = 0;
        std::string hash;
        bool there = false;
        bool wrote = false;
        bool ok = false;
    };
    std::vector<Copy> copies;
    std::map<std::string, std::size_t> copyOfTarget;
    std::vector<char> wroteGroup;

    SurfaceNumbers surfaces(library);
    std::set<std::string> seenTexture;
    for (auto& [id, group] : groups) {
        const std::string pascal = pascalOf(group.asset);

        const std::map<std::string, const NativeInstance*>& instanceByHash = placedOf[id];

        // Slot name to material, in the order the slots appear.
        struct SlotUse {
            std::string slot;
            const NativeMaterial* material = nullptr;
        };
        std::vector<SlotUse> uses;
        std::set<std::string> takenSlots;
        std::vector<const NativeMaterial*> used;
        std::string source = group.meshes.empty() ? std::string() : group.meshes.front()->library->key;
        for (const LinkBundleMesh* mesh : group.meshes) {
            const auto instance = instanceByHash.find(mesh->hash);
            const auto native = sceneMeshByHash.find(mesh->hash);
            for (std::size_t j = 0; j < mesh->slots.size(); ++j) {
                const std::string slot = keySafe(mesh->slots[j]);
                if (!takenSlots.insert(lowered(slot)).second) continue;
                const NativeMaterial* material = nullptr;
                if (instance != instanceByHash.end() && j < instance->second->materials.size() && !instance->second->materials[j].empty()) {
                    const auto found = materialByKey.find(instance->second->materials[j]);
                    if (found != materialByKey.end()) material = found->second;
                }
                if (!material && native != sceneMeshByHash.end() && j < native->second->submeshes.size()) {
                    if (const std::size_t found = shown.ofSlot(native->second->submeshes[j].slot); found != SceneMaterials::kNone) material = &scene.materials[found];
                }
                uses.push_back({slot, material});
                if (material && std::find(used.begin(), used.end(), material) == used.end()) used.push_back(material);
            }
        }

        std::string key = isHex16(source) ? source : std::string();
        if (key.empty()) {
            const AssetGlbManifestRead manifest = readAssetGlbManifest(library.assetItems / pathFromUtf8(group.asset));
            if (manifest.status.ok() && isHex16(manifest.manifest.key)) key = manifest.manifest.key;
            // The manifest speaks of asset.glb, so an accepted lighter copy gives the asset a key of its own.
            const std::string copyHash = key.empty() ? std::string() : lighter::hashInUse(library.assetItems / pathFromUtf8(group.asset));
            if (!copyHash.empty()) key = textKey(key + "|" + copyHash);
        }
        if (key.empty()) {
            std::string text = group.asset;
            for (const NativeMaterial* m : used) text += "|" + m->hash;
            for (const LinkBundleMesh* mesh : group.meshes) text += "|" + mesh->hash;
            key = textKey(text);
        }
        // A variant changes with the library materials on its slots too, not only with the asset.
        std::string looks;
        for (const NativeMaterial* m : used) {
            if (isAssetMaterial(*m) && !m->library.empty()) looks += "|" + m->hash;
        }
        if (!looks.empty()) key = textKey(key + looks);

        const fs::path assetFolder = library.root / pathFromUtf8(kNativeLibraryCacheFolder) /
                                     pathFromUtf8(pascal + "_" + key + (group.variant.empty() ? std::string() : "_" + group.variant));
        std::error_code ec;
        fs::create_directories(assetFolder / "Textures", ec);
        if (ec) {
            outcome.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(assetFolder) + " could not be made.");
            return outcome;
        }
        bool wrote = false;

        // The textures the materials use, each once by file, named inside Textures/.
        std::map<std::string, std::string> textureFile; // content hash and kind to the name inside the export folder
        std::map<std::string, std::string> fileOfName;  // lower case name to the source file that took it
        std::map<std::string, LibraryTexture> listed;   // source file to its entry
        for (const NativeMaterial* m : used) {
            for (const LibraryTexture& t : m->textures) {
                const std::string sourceName = pathToUtf8(t.file);
                if (listed.count(sourceName) != 0) continue;
                std::string name = fileSafe(pathToUtf8(t.file.filename()));
                const auto taken = fileOfName.find(lowered(name));
                if (taken != fileOfName.end() && taken->second != sourceName) {
                    const fs::path asPath = pathFromUtf8(name);
                    name = pathToUtf8(asPath.stem()) + "_" + t.hash.substr(0, 6) + pathToUtf8(asPath.extension());
                }
                fileOfName[lowered(name)] = sourceName;
                const fs::path target = assetFolder / "Textures" / pathFromUtf8(name);
                // Files of one content can get one name. They are copied once; of two contents the last one stays.
                const auto [place, fresh] = copyOfTarget.emplace(lowered(pathToUtf8(target)), copies.size());
                if (fresh) copies.push_back({t.file, target, wroteGroup.size(), t.hash});
                else if (t.hash.empty() || copies[place->second].hash != t.hash) copies[place->second] = {t.file, target, wroteGroup.size(), t.hash};
                textureFile.emplace(nativeTextureKey(t), "Textures/" + name);
                LibraryTexture entry = t;
                entry.file = target.lexically_normal();
                if (entry.bits != 8 && entry.bits != 16) entry.bits = 8;
                listed.emplace(sourceName, std::move(entry));
            }
        }

        // The materials file: one entry per material the slots show, slots by their file safe names.
        ExportMaterialSet set;
        std::map<const NativeMaterial*, std::string> keyOf;
        std::set<std::string> takenKeys;
        for (const NativeMaterial* m : used) {
            std::string unique = keySafe(m->key);
            for (int n = 2; !takenKeys.insert(lowered(unique)).second; ++n) unique = keySafe(m->key) + "_" + std::to_string(n);
            keyOf[m] = unique;
            ExportMaterial entry = nativeExportMaterial(*m, textureFile, catalog.get());
            if (!entry.extraTextures.empty()) entry.surfaceValues = surfaces.of(*m);
            entry.key = unique;
            entry.name = m->key;
            set.materials.push_back(std::move(entry));
        }
        for (const SlotUse& use : uses) {
            const NativeMaterial* material = use.material ? use.material : (used.empty() ? nullptr : used.front());
            if (!material) continue;
            ExportSlot slot;
            slot.slot = use.slot;
            slot.material = keyOf[material];
            slot.base = use.slot;
            set.slotList.push_back(std::move(slot));
        }
        if (set.materials.empty()) {
            ExportMaterial neutral;
            neutral.key = "Neutral";
            neutral.name = "Neutral";
            set.materials.push_back(std::move(neutral));
            for (ExportSlot& slot : set.slotList) slot.material = "Neutral";
            if (set.slotList.empty()) set.slotList.push_back({"default", "Neutral", "default", std::nullopt});
        }
        std::sort(set.materials.begin(), set.materials.end(), [](const ExportMaterial& a, const ExportMaterial& b) { return a.key < b.key; });
        std::sort(set.slotList.begin(), set.slotList.end(), [](const ExportSlot& a, const ExportSlot& b) { return a.slot < b.slot; });

        const std::string materialsName = pascal + std::string(kExportMaterialsSuffix);
        const std::string materialsText = exportMaterialsToJson(set, pascal).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        const fs::path materialsFile = assetFolder / pathFromUtf8(materialsName);
        if (readText(materialsFile) != materialsText) {
            if (const Status written = fileio::writeAtomic(materialsFile, materialsText); !written.ok()) {
                outcome.status = written;
                return outcome;
            }
            wrote = true;
        }
        // The plugin builds the meshes from the asset's GLB, so no .fbx is written; an empty one an older send left
        // behind is removed.
        const std::string meshName = pascal + ".fbx";
        fs::remove(assetFolder / pathFromUtf8(meshName), ec);
        wroteGroup.push_back(wrote ? 1 : 0);

        LibraryExport exported;
        exported.kind = LibraryEntryKind::Asset;
        exported.id = group.asset;
        exported.key = key;
        exported.variant = group.variant;
        exported.folder = assetFolder;
        exported.meshFile = meshName;
        exported.pluginBuilt = true;
        exported.materialsFile = materialsName;
        for (const LinkBundleMesh* mesh : group.meshes) {
            exported.meshes.push_back(mesh->asset);
            exported.translucent.push_back(mesh->translucent);
            exported.triangles.push_back(mesh->triangles);
        }
        outcome.exports.push_back(std::move(exported));
        for (auto& [file, texture] : listed) {
            if (seenTexture.insert(pathToUtf8(texture.file)).second) outcome.textures.push_back(texture);
        }
    }

    tbb::parallel_for(std::size_t(0), copies.size(), [&](std::size_t i) {
        std::error_code exists;
        copies[i].there = fs::is_regular_file(copies[i].from, exists);
        copies[i].ok = copies[i].there && copyFreshFile(copies[i].from, copies[i].to, &copies[i].wrote);
    });
    for (const Copy& copy : copies) {
        if (!copy.there) {
            outcome.status = fail(ErrorCode::NotFound, "The texture " + pathToUtf8(copy.from) + " of a library asset is missing.");
            return outcome;
        }
        if (!copy.ok) {
            outcome.status = fail(ErrorCode::CannotWrite, "The texture " + pathToUtf8(copy.from) + " could not be put in " + pathToUtf8(copy.to.parent_path()) + ".");
            return outcome;
        }
        if (copy.wrote) wroteGroup[copy.group] = 1;
    }
    for (const char made : wroteGroup) ++(made ? outcome.made : outcome.reused);

    outcome.manifestName = std::string(stem) + std::string(kLibraryManifestSuffix);
    const std::string text = libraryManifestToJson(outcome.exports, outcome.textures).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    outcome.status = fileio::writeAtomic(folder / pathFromUtf8(outcome.manifestName), text);
    if (!outcome.status.ok()) outcome.manifestName.clear();
    return outcome;
}

}
