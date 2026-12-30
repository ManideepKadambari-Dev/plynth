#include "plynth/core/EngineSync.h"

#include "FileIo.h"

#include "plynth/core/EngineLink.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxAssetNameLength = 128;

// Sixteen hex digits of the 64 bit FNV-1a hash of some bytes. Only used to tell two versions of a file apart.
std::string fnvHex(std::string_view bytes)
{
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char c : bytes) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    static const char* digits = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = digits[hash & 0xF];
        hash >>= 4;
    }
    return out;
}

// The hash of a file's bytes and size; empty when it cannot be read.
std::string fileHash(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return fnvHex(bytes) + "-" + std::to_string(bytes.size());
}

// A mesh name cut to the longest an asset name may be, as the job does.
std::string assetOf(std::string name)
{
    if (name.size() > kMaxAssetNameLength) name.resize(kMaxAssetNameLength);
    return name;
}

// The parts a run must send for a group file's meshes to count as delivered.
EngineSendSet needsOfFile(const ExportFileOutput& file)
{
    if (file.role == "parts") return EngineSendSet{false, true, true};
    if (file.group == "structure" || file.group == "surfaces") return EngineSendSet{true, false, false};
    if (file.group.rfind("furniture", 0) == 0) return EngineSendSet{false, false, true};
    return EngineSendSet{};
}

// True when everything a fingerprint needs is on in the delivered set.
bool covered(const EngineSendSet& needs, const EngineSendSet& delivered)
{
    return (!needs.shell || delivered.shell) && (!needs.openings || delivered.openings) && (!needs.props || delivered.props);
}

// Adds a fingerprint for every entry of the materials file.
void addMaterials(const fs::path& file, std::vector<EngineFingerprint>& out)
{
    if (file.empty()) return;
    std::ifstream in(file, std::ios::binary);
    if (!in) return;
    const Json json = Json::parse(in, nullptr, false);
    if (json.is_discarded() || !json.is_object() || !json.contains("materials") || !json["materials"].is_array()) return;
    for (const Json& entry : json["materials"]) {
        if (!entry.is_object() || !entry.contains("key") || !entry["key"].is_string()) continue;
        out.push_back({std::string(kFingerprintMaterial), entry["key"].get<std::string>(), fnvHex(entry.dump(-1, ' ', false, Json::error_handler_t::replace)), EngineSendSet{}});
    }
}

}

// The key an item has in sent.json.
std::string fingerprintKey(std::string_view kind, std::string_view name)
{
    return std::string(kind) + "/" + std::string(name);
}

// Every mesh, material and texture of an export, with a hash for each.
std::vector<EngineFingerprint> exportFingerprints(const ExportReport& exported)
{
    std::vector<EngineFingerprint> out;
    std::set<std::string> seen;
    for (const ExportFileOutput& file : exported.fileOutputs) {
        for (const ExportMeshOutput& mesh : file.meshes) {
            const std::string asset = assetOf(mesh.name);
            if (asset.empty() || !seen.insert(asset).second) continue;
            out.push_back({std::string(kFingerprintMesh), asset, mesh.hash, needsOfFile(file)});
        }
    }
    // A native link export has no group files: its building meshes are the entries of the link bundle.
    if (!exported.linkBundleFile.empty()) {
        std::ifstream in(exported.linkBundleFile, std::ios::binary);
        const Json bundle = in ? Json::parse(in, nullptr, false) : Json(nullptr);
        if (bundle.is_object() && bundle.contains("meshes") && bundle["meshes"].is_array()) {
            for (const Json& mesh : bundle["meshes"]) {
                if (!mesh.is_object() || mesh.contains("library") || !mesh.contains("asset") || !mesh["asset"].is_string()) continue;
                const std::string asset = assetOf(mesh["asset"].get<std::string>());
                const std::string hash = mesh.contains("hash") && mesh["hash"].is_string() ? mesh["hash"].get<std::string>() : std::string();
                if (asset.empty() || !seen.insert(asset).second) continue;
                out.push_back({std::string(kFingerprintMesh), asset, hash, EngineSendSet{true, false, false}});
            }
        }
    }
    addMaterials(exported.materialsFile, out);
    for (const ExportTextureOutput& texture : exported.budget.textures) {
        if (texture.file.empty()) continue;
        std::string hash = texture.hash;
        if (hash.empty() && !exported.texturesFolder.empty()) hash = fileHash(exported.texturesFolder / pathFromUtf8(texture.file));
        out.push_back({std::string(kFingerprintTexture), texture.file, hash, EngineSendSet{}});
    }
    return out;
}

// Counts the entries of a list that changed.
int EngineChanges::changedCount(const std::map<std::string, bool>& list) const
{
    return static_cast<int>(std::count_if(list.begin(), list.end(), [](const auto& entry) { return entry.second; }));
}

// Counts the entries of a list that did not change.
int EngineChanges::unchangedCount(const std::map<std::string, bool>& list) const
{
    return static_cast<int>(list.size()) - changedCount(list);
}

// Compares this export with the last good send.
EngineChanges detectChanges(const std::vector<EngineFingerprint>& now, const std::map<std::string, std::string>& sent, bool reuse)
{
    EngineChanges changes;
    changes.everything = !reuse || sent.empty();
    for (const EngineFingerprint& item : now) {
        bool changed = changes.everything || item.hash.empty();
        if (!changed) {
            const auto found = sent.find(fingerprintKey(item.kind, item.name));
            changed = found == sent.end() || found->second != item.hash;
        }
        std::map<std::string, bool>& list = item.kind == kFingerprintMesh       ? changes.meshes
                                            : item.kind == kFingerprintMaterial ? changes.materials
                                                                                : changes.textures;
        list[item.name] = changed;
    }
    return changes;
}

// The job's "changed" section.
Json changesToJson(const EngineChanges& changes)
{
    const auto list = [](const std::map<std::string, bool>& entries) {
        Json out = Json::object();
        for (const auto& [name, changed] : entries) out[name] = changed;
        return out;
    };
    return Json{{"everything", changes.everything},
                {"meshes", list(changes.meshes)},
                {"materials", list(changes.materials)},
                {"textures", list(changes.textures)}};
}

// Sets the changed flags of an assembly.
void applyChangesToAssembly(ExportAssembly& assembly, const EngineChanges& changes)
{
    const auto flag = [](const std::map<std::string, bool>& list, const std::string& name) {
        const auto found = list.find(name);
        return found == list.end() ? true : found->second;
    };
    for (AssemblyMesh& mesh : assembly.meshes) mesh.changed = flag(changes.meshes, mesh.asset);
    for (AssemblyMaterial& material : assembly.materials) material.changed = flag(changes.materials, material.key);
    for (AssemblyTexture& texture : assembly.textures) {
        constexpr std::string_view folder = "Textures/";
        const std::string inside = texture.file.rfind(folder, 0) == 0 ? texture.file.substr(folder.size()) : texture.file;
        texture.changed = flag(changes.textures, inside);
    }
}

// The record after a good run.
std::map<std::string, std::string> nextSentRecord(const std::vector<EngineFingerprint>& now,
                                                  const std::map<std::string, std::string>& previous, const EngineSendSet& delivered)
{
    std::map<std::string, std::string> out;
    for (const EngineFingerprint& item : now) {
        const std::string key = fingerprintKey(item.kind, item.name);
        if (!item.hash.empty() && covered(item.needs, delivered)) {
            out[key] = item.hash;
        } else if (const auto old = previous.find(key); old != previous.end()) {
            out[key] = old->second;
        }
    }
    return out;
}

// Writes sent.json.
Status writeSentRecord(const fs::path& projectFolder, std::string_view linkId, const fs::path& targetRoot,
                       const std::map<std::string, std::string>& assets)
{
    const fs::path folder = linkFolder(projectFolder, linkId);
    std::error_code ec;
    fs::create_directories(folder, ec);
    return fileio::writeAtomic(folder / pathFromUtf8(kLinkSentFileName), sentRecordToJson(targetRoot, assets).dump(2) + "\n");
}

}
