#include "plynth/core/native/NativeExport.h"

#include "../BuildLockFiles.h"
#include "../BuiltPlan.h"
#include "../FileIo.h"
#include "../Sha1.h"
#include "ExportChecks.h"
#include "ExportStamp.h"
#include "GlbInternal.h"
#include "KeptWork.h"
#include "ReplacedFiles.h"
#include "ReportFacts.h"
#include "SurfaceNumbers.h"
#include "steps/BuildingGlass.h"
#include "steps/ExportState.h"

#include "plynth/core/Build.h"
#include "plynth/core/GameplayData.h"
#include "plynth/core/LicenseReport.h"
#include "plynth/core/LightBudgetPlan.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/LicensedItems.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/BuildResolve.h"
#include "plynth/core/Generators.h"
#include "plynth/core/QualityTargets.h"
#include "plynth/core/catalog/BuildChoices.h"
#include "plynth/core/native/NativeBudget.h"
#include "plynth/core/native/NativeChecks.h"
#include "plynth/core/native/NativeFarBake.h"
#include "plynth/core/native/NativeKit.h"
#include "plynth/core/native/NativeLods.h"
#include "plynth/core/native/SceneMaterials.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/IesProfiles.h"
#include "plynth/core/JobProgress.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/PathLength.h"
#include "plynth/core/Process.h"
#include "plynth/core/Project.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/BudgetChoices.h"
#include "plynth/core/catalog/MaterialMaps.h"
#include "plynth/core/native/GlbReader.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>
#include <string_view>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using lockfile::createExclusive;
using lockfile::epochSeconds;
using lockfile::lockIsLive;

// Holds build.lock while an export runs and removes it at the end, as the Blender export does.
class Lock {
public:
    bool take(const fs::path& file)
    {
        std::ostringstream text;
        const ProcessIdentity me = currentProcess();
        text << me.pid << " " << me.startKey << " " << epochSeconds() << "\n";
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (createExclusive(file, text.str())) {
                file_ = file;
                return true;
            }
            std::error_code ec;
            if (!fs::exists(file, ec)) continue;
            if (lockIsLive(file)) return false;
            fs::remove(file, ec);
        }
        return false;
    }

    ~Lock()
    {
        if (file_.empty()) return;
        std::error_code ec;
        fs::remove(file_, ec);
    }

private:
    fs::path file_;
};

long long since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// The channel an extra texture role names, if any.
std::optional<MapChannel> extraChannel(const std::string& role)
{
    for (const MapChannel channel : extraMapChannels()) {
        if (mapChannelName(channel) == role) return channel;
    }
    return std::nullopt;
}

// Letters, digits and underscores only: the form material keys and slot names must have in the materials file.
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

// The places of the materials the building's own meshes show, for a link: the glass of a library asset is a part of the
// building's glass, so its material goes with the building.
std::set<std::size_t> buildingLooks(const NativeScene& scene)
{
    std::set<std::size_t> out;
    const SceneMaterials look(scene);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.library || inst.mesh >= scene.meshes.size()) continue;
        const std::vector<NativeSubmesh>& submeshes = scene.meshes[inst.mesh].submeshes;
        for (std::size_t s = 0; s < submeshes.size(); ++s) out.insert(look.of(inst, s, submeshes[s].slot));
    }
    return out;
}

// The export materials file's set for the scene: each material with its texture files inside the export folder. A link
// leaves out the materials of library assets ("asset:<id>:..."): they live in each asset's own materials file, which the
// library manifest lists, unless a piece of the building itself shows one, such as a catalog door leaf that swings or the
// glass of an asset. A plain export has no such files, so its set names the asset each of them belongs to. A link also
// leaves out the far version's material, which the engine side makes from its pictures. Every part slot is listed with the
// material of the shared slot it came from.
ExportMaterialSet materialSetOf(const NativeScene& scene, const nativeexport::State& state, bool link, const MaterialCatalog* catalog,
                                const std::optional<LibraryPaths>& library)
{
    std::map<std::string, std::string> safeKey;
    ExportMaterialSet set;
    std::set<std::string> taken;
    std::set<std::string> takenSlots;
    const std::set<std::size_t> ownLooks = link ? buildingLooks(scene) : std::set<std::size_t>{};
    for (const NativeMaterial& m : scene.materials) {
        const bool ofAsset = isAssetMaterial(m);
        if (ofAsset && link && ownLooks.count(static_cast<std::size_t>(&m - scene.materials.data())) == 0) continue;
        if (link && m.key == farMaterialKey(scene.building)) continue;
        std::string key = keySafe(m.key);
        for (int n = 2; !taken.insert(key).second; ++n) key = keySafe(m.key) + "_" + std::to_string(n);
        safeKey[m.key] = key;
        ExportMaterial entry = nativeExportMaterial(m, state.textureFile, catalog);
        if (library && !entry.extraTextures.empty()) entry.surfaceValues = nativeSurfaceNumbers(m, *library);
        entry.key = key;
        entry.name = m.key;
        if (ofAsset) {
            const std::string rest = m.key.substr(kAssetMaterialPrefix.size());
            entry.asset = rest.substr(0, rest.find(':'));
            entry.material.clear();
        }
        set.materials.push_back(std::move(entry));
        std::string slotName = keySafe(m.slot);
        std::string lower = slotName;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!takenSlots.insert(lower).second) continue;
        ExportSlot slot;
        slot.slot = slotName;
        slot.material = key;
        slot.base = slotName;
        set.slotList.push_back(std::move(slot));
    }
    for (const UsedPartSlot& used : state.partSlots) {
        const auto shown = scene.partSlots.find(used.name);
        const std::string name = keySafe(used.name);
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (shown == scene.partSlots.end() || safeKey.count(shown->second) == 0 || !takenSlots.insert(lower).second) continue;
        ExportSlot slot;
        slot.slot = name;
        slot.material = safeKey[shown->second];
        slot.base = keySafe(used.base);
        for (const PartSlot& info : state.partInfo) {
            if (info.name == used.name) slot.part = info;
        }
        set.slotList.push_back(std::move(slot));
    }
    std::sort(set.materials.begin(), set.materials.end(), [](const ExportMaterial& a, const ExportMaterial& b) { return a.key < b.key; });
    std::sort(set.slotList.begin(), set.slotList.end(), [](const ExportSlot& a, const ExportSlot& b) { return a.slot < b.slot; });
    return set;
}


// What decides an export's files: the build, the project's plan and every setting the steps read. When it equals the
// stamp the last export left, that export's files are still right and the export is not made again. Every field of the
// shaping is listed by hand, so a new field must be added here.
std::string exportStamp(const ExportRequest& request, const fs::path& glbFile, const std::string& planFingerprint, int optionBits)
{
    std::error_code ec;
    Sha1 sha;
    const auto text = [&](const std::string& value) {
        sha.add(value);
        sha.add("|");
    };
    const auto number = [&](long long value) { text(std::to_string(value)); };
    text(std::string(__DATE__) + " " + __TIME__);
    // The program itself: a new build of Plynth never keeps an older build's export.
    {
#ifdef _WIN32
        wchar_t program[MAX_PATH];
        const DWORD got = GetModuleFileNameW(nullptr, program, MAX_PATH);
        if (got > 0 && got < MAX_PATH) {
            const fs::path exe(program);
            number(static_cast<long long>(fs::file_size(exe, ec)));
            number(static_cast<long long>(fs::last_write_time(exe, ec).time_since_epoch().count()));
        }
#endif
    }
    number(static_cast<long long>(fs::file_size(glbFile, ec)));
    number(static_cast<long long>(fs::last_write_time(glbFile, ec).time_since_epoch().count()));
    text(planFingerprint);
    const ExportSettings& s = request.settings;
    number(static_cast<int>(s.profile));
    number(s.force);
    number(s.write);
    const ExportShaping& h = s.shaping;
    for (const bool flag : {h.removeHiddenFaces, h.instances, h.splitByFloor, h.translucentApart, h.packOrm, h.nanite, h.partsApart,
                            h.lighten, h.shareRepeats, h.atlas, h.trimSheet, h.bakeWear, h.splitInterior, h.exteriorOnly, h.fakeInteriors,
                            h.glassTogether, h.surfacesApart, h.mergeParts, h.interiorFloors, h.roomColour}) {
        number(flag);
    }
    number(h.maxMeshSlots);
    number(h.lodCount);
    number(h.fakeInteriorsCell);
    text(h.collision);
    text(h.fakeInteriorsFolder);
    // The room pictures of the user's own folder, so a changed picture makes the atlas again. A shell only export uses
    // them with the switch off too.
    if (!h.fakeInteriorsFolder.empty()) {
        std::set<std::string> pictures;
        for (fs::directory_iterator it(pathFromUtf8(h.fakeInteriorsFolder), ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code one;
            const auto size = fs::file_size(it->path(), one);
            if (one) continue;
            pictures.insert(pathToUtf8(it->path().filename()) + "|" + std::to_string(size) + "|" +
                            std::to_string(fs::last_write_time(it->path(), one).time_since_epoch().count()));
        }
        for (const std::string& picture : pictures) text(picture);
    }
    for (const std::string& e : h.extras) text(e);
    for (const std::string& m : h.libraryMaterials) text(m);
    text(farProxyBudgetToJson(request.project.settings.budget.farProxy).dump());
    number(request.project.settings.budget.textureSize.value_or(0));
    number(request.project.settings.budget.smallItemTextureSize.value_or(0));
    text(partTextureBudgetToJson(request.project.settings.budget.partTextures).dump());
    text(request.project.settings.qualityTarget);
    text(request.project.settings.name);
    number(request.kit);
    number(request.gameplay);
    number(request.lightRules.unreal);
    number(request.lightRules.shadowsPerRoom);
    number(request.lightRules.allShadows);
    text(lightBudgetToJson(request.project.settings.budget.lightBudget).dump());
    number(request.project.settings.budget.lights.value_or(-1));
    number(request.project.settings.budget.shadowLights.value_or(-1));
    // The lights of a lamp asset and their IES profiles are read from the library when the send is made, so a change to an
    // asset the plan places, or to a profile, makes the export again.
    if (request.library) {
        std::set<fs::path> read;
        for (const Floor& floor : request.project.plan.floors) {
            for (const Item& item : floor.items) {
                if (!item.asset.empty()) read.insert(request.library->assetItems / pathFromUtf8(item.asset) / "info.json");
            }
            for (const LightMarker& light : floor.lights) {
                if (light.asset && !light.asset->empty()) read.insert(request.library->assetItems / pathFromUtf8(*light.asset) / "info.json");
            }
        }
        for (fs::directory_iterator it(iesFolder(request.library->root), ec), end; !ec && it != end; it.increment(ec)) read.insert(it->path());
        for (const fs::path& file : read) {
            std::error_code one;
            text(pathToUtf8(file.filename()));
            number(static_cast<long long>(fs::file_size(file, one)));
            number(static_cast<long long>(fs::last_write_time(file, one).time_since_epoch().count()));
        }
    }
    number(request.lods ? (*request.lods ? 1 : 2) : 0);
    number(optionBits);
    number(request.library ? 1 : 0);
    return sha.finish();
}

// The build plan of the project, made as the native build makes it, for the far version to close its openings with.
struct FarPlan {
    std::unique_ptr<AssetCatalog> assets;
    std::unique_ptr<MaterialCatalog> materials;
    std::optional<GeneratorLibrary> generators;
    std::optional<ResolvedBuild> resolved;
    std::optional<BuildPlan> plan;
};

FarPlan makeFarPlan(const Project& project, const std::optional<LibraryPaths>& library)
{
    FarPlan out;
    BuildAssetSource source;
    BuildMaterialSource materialSource;
    if (library) {
        Status opened;
        out.assets = AssetCatalog::open(*library, opened);
        if (out.assets) source = buildAssetSourceFor(*out.assets);
        out.materials = MaterialCatalog::open(*library, opened);
        if (out.materials) materialSource = buildMaterialSourceFor(*out.materials);
        out.generators = loadGeneratorFolder(library->generators);
    }
    const GeneratorLibrary none{};
    const GeneratorLibrary* generators = source ? (out.generators ? &*out.generators : &none) : nullptr;
    const BuildChoices choices = buildChoicesFrom(out.assets.get(), out.materials.get());
    out.resolved = resolveBuild(project, choices);
    out.plan = makeBuildPlan(out.resolved->project, source, materialSource, generators, &choices);
    return out;
}

const char* stageMessage(ExportStage stage)
{
    switch (stage) {
    case ExportStage::Preparing: return "Preparing the export.";
    case ExportStage::Building: return "Writing the files.";
    case ExportStage::Finishing: return "Finishing the export.";
    case ExportStage::Done: return "The export is done.";
    }
    return "";
}

// Reads the built GLB. A texture file keeps the hash an earlier export worked out for as long as the file stays the same, so
// only new and changed textures are read.
GlbRead readBuiltGlb(const fs::path& file, GlbReadOptions options, const fs::path& recordFile)
{
    const auto started = fs::file_time_type::clock::now().time_since_epoch().count();
    keptwork::Records records(recordFile);
    std::map<std::string, std::string> known;
    for (const auto& [name, record] : records.all()) {
        if (keptwork::markText(keptwork::markOf(pathFromUtf8(name))) != record.first) continue;
        const auto hash = records.find(name, record.first);
        if (hash && hash->is_string()) known[name] = hash->get<std::string>();
    }
    options.textureHashes = &known;
    std::map<std::string, std::string> made;
    GlbRead read = glbi::readGlbNotingHashes(file, options, made);
    for (const auto& [name, hash] : made) {
        // A file written since the reading began may not be the one the hash is of.
        const std::optional<keptwork::FileMark> mark = keptwork::markOf(pathFromUtf8(name));
        if (hash.empty() || !mark || mark->time >= started) continue;
        records.put(name, keptwork::markText(mark), hash);
    }
    records.save();
    return read;
}

// The rooms and lights of the built plan and the light plan an Unreal send follows: which lights are real, which
// cast shadows and how far each reaches.
struct SendLights {
    Project built;
    BuildPlan geometry;
    GameplayData data;
    LightBudgetPlan plan;
};

SendLights sendLights(const ExportRequest& request, const std::optional<BuiltPlan>& builtPlan)
{
    SendLights out;
    out.built = request.project;
    if (builtPlan) out.built.plan = builtPlan->plan;
    std::unique_ptr<AssetCatalog> assetCatalog;
    std::unique_ptr<MaterialCatalog> materialCatalog;
    if (request.library) {
        Status opened;
        assetCatalog = AssetCatalog::open(*request.library, opened);
        materialCatalog = MaterialCatalog::open(*request.library, opened);
    }
    out.geometry = makeBuildPlan(out.built, assetCatalog ? buildAssetSourceFor(*assetCatalog) : BuildAssetSource{},
                                 materialCatalog ? buildMaterialSourceFor(*materialCatalog) : BuildMaterialSource{});
    std::vector<GameplayLight> lights = planLights(out.built.plan);
    std::set<Id> lampIds;
    for (const std::vector<SpotLight>& floor : out.geometry.spotLights) {
        for (const SpotLight& spot : floor) lampIds.insert(spot.id);
    }
    std::erase_if(lights, [&](const GameplayLight& light) { return lampIds.count(light.id) > 0; });
    for (GameplayLight& strip : planStripLights(out.built.plan, out.geometry.stripLights)) lights.push_back(std::move(strip));
    for (GameplayLight& spot : planSpotLights(out.built.plan, out.geometry.spotLights)) lights.push_back(std::move(spot));
    out.data = gameplayData(request.project.settings.name, out.built.plan, out.geometry.floors, lights);
    LightRules rules = request.lightRules;
    rules.unreal = true;
    out.plan = planLightBudget(out.data, request.project.settings.budget.lightBudget, rules);
    return out;
}

// Remakes the lights, markers, glow and tags of a scene with the light plan, as the export assembly made them before
// the native build: without it every light of the build casts shadows and Virtual Shadow Maps overflow in a
// furnished room.
void applyLightPlan(NativeScene& scene, const SendLights& lights)
{
    bool stripSlot = false;
    for (const NativeMaterial& m : scene.materials) stripSlot = stripSlot || m.slot == "Light_Strip" || m.key == "Light_Strip";
    AssemblyExtras extras = makeAssemblyExtras(lights.built, lights.geometry, stripSlot ? "Light_Strip" : std::string(), &lights.plan);
    scene.others = std::move(extras.components);
    scene.glow = std::move(extras.glow);
    scene.tags = std::move(extras.tags);
    if (scene.tags.empty()) scene.tags.push_back("Plynth.Building");
    // A door leaf or window sash that swings is tagged as one and, for a door, with the rooms it joins; it is no building
    // part any more, and the tags that name its library asset stay.
    for (NativeInstance& inst : scene.instances) {
        if (!inst.opening) continue;
        std::vector<std::string> tags = openingPieceTags(lights.built.plan, lights.data, inst.opening->opening, inst.opening->door);
        for (std::string& tag : inst.tags) {
            if (tag == "Plynth.Part" || tag.rfind("Part.Kind:", 0) == 0) continue;
            if (std::find(tags.begin(), tags.end(), tag) == tags.end()) tags.push_back(std::move(tag));
        }
        inst.tags = std::move(tags);
    }
}

// Writes the IES profiles the lights name beside the assembly, one IES/<name>.ies each. A light whose profile is nowhere
// to be found keeps its plain beam.
Status writeLightProfiles(NativeScene& scene, const std::optional<LibraryPaths>& library, const fs::path& exportDir)
{
    std::vector<std::string> names;
    for (const AssemblyComponent& c : scene.others) {
        if (!c.ies.empty()) names.push_back(c.ies);
    }
    std::vector<std::string> missing;
    if (const Status written = writeIesFiles(library ? library->root : fs::path(), names, exportDir / pathFromUtf8(kExportIesFolder), missing); !written.ok()) {
        return written;
    }
    for (AssemblyComponent& c : scene.others) {
        if (std::find(missing.begin(), missing.end(), c.ies) == missing.end()) continue;
        c.ies.clear();
        c.iesBrightness = false;
    }
    return {};
}

}

std::string nativeTextureKey(const LibraryTexture& texture)
{
    const std::string& role = texture.role;
    const char* kind = "mask";
    if (role == "base_color" || role == "emission" || role == "specular_tint" || role == "sheen_tint") kind = "colour";
    else if (role == "normal" || role == "coat_normal") kind = "normal";
    else if (role == "height") kind = "height";
    else if (role == "subsurface_radius") kind = "radius";
    return texture.hash + ":" + kind;
}

MaterialClass nativeMaterialClass(const NativeMaterial& m, const MaterialCatalog* catalog)
{
    const bool transmission = std::any_of(m.textures.begin(), m.textures.end(), [](const LibraryTexture& t) { return t.role == "transmission"; });
    if (transmission) return MaterialClass::Glass;
    if (!m.library.empty()) {
        std::optional<MaterialRecord> record;
        if (catalog) record = catalog->material(m.library);
        return record ? record->materialClass : guessMaterialClass(m.library, {}, {});
    }
    if (isAssetMaterial(m)) {
        const std::size_t name = m.key.find(':', kAssetMaterialPrefix.size());
        const MaterialClass found = guessMaterialClass(name == std::string::npos ? std::string() : m.key.substr(name + 1), {}, {});
        return found == MaterialClass::Glass ? MaterialClass::Other : found;
    }
    if (!m.surface.empty()) return neutralSurfaceClass(m.surface);
    const bool glows = m.emissionStrength > 0.0f && (m.emission[0] > 0.0f || m.emission[1] > 0.0f || m.emission[2] > 0.0f);
    return glows ? MaterialClass::Light : MaterialClass::Other;
}

ExportMaterial nativeExportMaterial(const NativeMaterial& m, const std::map<std::string, std::string>& textureFile, const MaterialCatalog* catalog)
{
    // The file of a texture inside the export folder: by its hash and kind, then by its hash, else its own path.
    const auto fileOf = [&](const LibraryTexture& t) {
        auto found = textureFile.find(nativeTextureKey(t));
        if (found == textureFile.end()) found = textureFile.find(t.hash);
        return found != textureFile.end() ? found->second : pathToUtf8(t.file);
    };
    ExportMaterial e;
    e.key = m.key;
    e.material = m.library;
    e.name = m.key;
    e.materialClass = nativeMaterialClass(m, catalog);
    // A glowing look, a light strip's or a bulb's, is no plain neutral surface that waits for a material.
    if (m.library.empty() && e.materialClass != MaterialClass::Light) e.surface = m.surface;
    e.blend = m.alpha == NativeAlpha::Opaque ? MaterialBlend::Opaque : (m.alpha == NativeAlpha::Mask ? MaterialBlend::Masked : MaterialBlend::Translucent);
    e.twoSided = m.doubleSided;
    // Only a cut-out of an asset names its level; the engine has its own for the rest.
    if (m.alpha == NativeAlpha::Mask && isAssetMaterial(m)) e.opacityClip = m.alphaCutoff;
    const LibraryTexture* packedPair = nullptr;
    for (const LibraryTexture& t : m.textures) {
        const std::string path = fileOf(t);
        if (t.role == "base_color") e.textures[0] = path;
        else if (t.role == "normal") e.textures[1] = path;
        else if (t.role == "roughness") e.textures[2] = path;
        else if (t.role == "metallic") e.textures[3] = path;
        else if (t.role == "opacity") e.textures[4] = path;
        else if (t.role == "occlusion") e.textures[5] = path;
        else if (t.role == "orm") e.ormTexture = path;
        else if (t.role == "metallic_roughness") packedPair = &t;
        else if (const auto channel = extraChannel(t.role)) e.extraTextures[*channel] = path;
        else continue;
        if (t.role != "metallic_roughness") e.textureHashes[t.role] = t.hash;
    }
    e.baseColour = {m.baseColour[0], m.baseColour[1], m.baseColour[2]};
    e.roughness = m.roughness;
    e.metallic = m.metallic;
    // A glTF metallic roughness map keeps roughness in green and metallic in blue, where the packed map has them, and
    // its factors multiply the map. Its red is unused, so occlusion is off and a separate occlusion map is dropped,
    // since the packed map replaces all three channels.
    if (packedPair && e.ormTexture.empty()) {
        e.ormTexture = fileOf(*packedPair);
        e.textureHashes["orm"] = packedPair->hash;
        e.textures[2].clear();
        e.textures[3].clear();
        e.textures[5].clear();
        e.textureHashes.erase("roughness");
        e.textureHashes.erase("metallic");
        e.textureHashes.erase("occlusion");
        e.settings.roughnessScale = m.roughness;
        e.settings.metallicScale = m.metallic;
        e.settings.occlusionStrength = 0.0;
    }
    e.opacity = m.baseColour[3];
    e.settings.worldTileSize = {m.tileSize, m.tileSize};
    if (m.emissionStrength > 0.0f) {
        e.settings.emissiveColour = std::array<double, 3>{m.emission[0], m.emission[1], m.emission[2]};
        e.settings.emissiveStrength = m.emissionStrength;
    }
    return e;
}

ExportReport runExport(const ExportRequest& request, const std::function<void(const ExportProgress&)>& onProgress, std::stop_token stop)
{
    const auto started = std::chrono::steady_clock::now();
    ExportReport report;
    report.format = "glb";
    report.forced = request.settings.force;
    report.checkedOnly = !request.settings.write;
    report.profile = request.settings.profile;
    const bool link = request.settings.profile == ExportProfile::Unreal;
    JobProgressFile* progressFile = nullptr;
    const auto progress = [&](ExportStage stage, const BlenderProgress& blender = {}) {
        if (progressFile) progressFile->update(exportStageName(stage), blender, stageMessage(stage));
        if (!onProgress) return;
        ExportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    progress(ExportStage::Preparing);

    std::error_code ec;
    if (!fs::is_directory(request.projectFolder, ec)) {
        report.status = fail(ErrorCode::NotFound, "The project folder " + pathToUtf8(request.projectFolder) + " does not exist.");
        return report;
    }
    const fs::path build = buildFolder(request.projectFolder);
    const fs::path glbFile = build / pathFromUtf8(kBuildGlbFileName);
    if (!fs::is_regular_file(glbFile, ec)) {
        report.status = fail(ErrorCode::NotFound, "Build the project first.");
        return report;
    }
    if (request.format && *request.format != "glb") {
        report.status = fail(ErrorCode::InvalidValue, "The native engine writes GLB files only. Use the format glb.");
        return report;
    }
    const std::string exporterId(exportModeName(request.project.settings.exportMode));
    report.exporter = exporterId;
    nativeexport::State state;
    state.link = link;
    state.write = request.settings.write;
    state.budget = request.project.settings.budget;
    if (!link) {
        ExportGroupReview review = reviewExportGroups(request.projectFolder, request.project);
        if (!review.status.ok()) {
            report.status = review.status;
            return report;
        }
        state.groups = std::move(review.groups);
        report.groupNotes = review.notes;
        // A GLB always holds its pictures, whatever an older project or a script chose for FBX.
        state.embedTextures = true;
        state.lods = request.lods ? *request.lods : review.options.plain.lods;
    } else {
        state.lods = request.lods ? *request.lods : false;
    }
    report.embedded = state.embedTextures;
    // The choices of the request, the project's quality target and the project's saved shared options together.
    ExportShaping shaping = request.settings.shaping;
    applyProjectQualityTarget(shaping, request.project.settings);
    {
        const ExportOptionsRead saved = readExportOptions(request.projectFolder);
        const SharedExportOptions shared = saved.status.ok() ? saved.options.shared : SharedExportOptions{};
        // A link's own request already holds the saved choice, or the one made for this send only.
        state.shellOnly = shaping.shellOnly || (!link && shared.shellOnly);
        state.interiorFloors = link && !state.shellOnly && setsFloorsApart(shaping, request.project.plan.floors.size());
        state.splitInterior = shaping.splitInterior || shared.splitInterior || state.interiorFloors;
        state.exteriorOnly = shaping.exteriorOnly || shared.exteriorVersion;
        state.removeHiddenFaces = shaping.removeHiddenFaces;
        state.packOrm = shaping.packOrm;
        state.atlas = shaping.atlas || shared.atlas;
        state.trimSheet = shaping.trimSheet || shared.trimSheets;
        state.bakeWear = shaping.bakeWear || shared.bakeWear;
        if (state.shellOnly) {
            // The outside is all there is, so it is neither split nor made twice, and its windows need rooms to show.
            shaping.fakeInteriors = true;
            shaping.splitInterior = shaping.exteriorOnly = false;
            state.splitInterior = state.exteriorOnly = false;
        }
        state.fakeInteriors = shaping.fakeInteriors && request.settings.write;
        state.wantsRoomColour = shaping.roomColour && !state.fakeInteriors && request.settings.write;
        state.interiorsFolder = shaping.fakeInteriorsFolder;
        state.interiorsCell = shaping.fakeInteriorsCell;
        state.shaping = shaping;
    }
    for (ExportGroup& g : state.groups) {
        if (g.name.empty()) {
            const std::string stem = pathToUtf8(pathFromUtf8(g.file).stem());
            g.name = stem.empty() ? g.id : stem;
        }
    }

    const fs::path exportDir = request.outputFolder.empty() ? exportFolder(request.projectFolder) : request.outputFolder;
    const fs::path staging = exportDir / pathFromUtf8(kExportStagingFolder);
    report.reportFile = exportDir / pathFromUtf8(kExportReportFileName);
    {
        // The longest names the export writes: a group's file, a link's data files and the files of its meshes.
        std::vector<std::string> names;
        for (const ExportGroup& g : state.groups) names.push_back(g.file);
        const std::string stem = exportFileStem(request.project.settings.name);
        names.push_back(stem + std::string(kExportMaterialsSuffix));
        if (link) names.push_back(stem + std::string(kKitLayoutSuffix));
        report.status = checkExportPaths(request.projectFolder, exportDir, names);
        constexpr std::size_t kMeshFileName = 44; // 40 digits and ".glb"
        if (report.status.ok() && link) report.status = checkWritePath(exportDir, 2 + kLinkMeshesFolder.size() + kMeshFileName, "export");
        if (!report.status.ok()) return report;
    }

    Lock lock;
    if (!lock.take(build / pathFromUtf8(kBuildLockFileName))) {
        report.status = fail(ErrorCode::InUse, "A build or another export of this project is running.");
        return report;
    }
    const lockfile::CancelWatch cancelWatch(build, stop);
    stop = cancelWatch.token();
    report.jobId = newJobId("export");
    report.startedAt = sessionNow();
    JobProgressFile shownProgress(build, "export", report.jobId, report.startedAt);
    shownProgress.update(exportStageName(ExportStage::Preparing), {}, stageMessage(ExportStage::Preparing));
    progressFile = &shownProgress;
    report.planFingerprint = planFingerprint(request.project);

    // An export whose inputs equal the last one's keeps its files, which is most sends of an unchanged building.
    const std::string stamp = request.settings.write && request.reuse ? exportStamp(request, glbFile, report.planFingerprint, (state.splitInterior ? 1 : 0) | (state.exteriorOnly ? 2 : 0) | (state.packOrm ? 4 : 0) | (state.atlas ? 8 : 0) | (state.trimSheet ? 16 : 0) | (state.bakeWear ? 32 : 0) | (state.shellOnly ? 64 : 0)) + exportStampExtras(request, exportDir) : std::string();
    // A plain export folder holds only what the user asked for, so its stamp waits in the build folder.
    const fs::path stampFile = (link ? exportDir : build) / "export_stamp.txt";
    if (!stamp.empty()) {
        std::ifstream in(stampFile, std::ios::binary);
        std::string previous;
        std::string files;
        if (in) std::getline(in, previous);
        if (in) std::getline(in, files);
        if (previous == stamp) {
            const ExportReportRead kept = readExportReportIn(exportDir);
            const auto picturesThere = [&] {
                if (!shaping.fakeInteriors) return true;
                const std::optional<ExportInteriors>& rooms = kept.report.interiors;
                return rooms && (rooms->rooms == 0 || (fs::is_regular_file(rooms->file, ec) && fs::is_regular_file(exportDir / pathFromUtf8(rooms->atlas), ec)));
            };
            const auto filesThere = [&] {
                if (!link) return exportedFilesMark(kept.report) == files;
                return fs::is_regular_file(kept.report.linkBundleFile, ec) && fs::is_regular_file(kept.report.assemblyFile, ec) &&
                       fs::is_regular_file(kept.report.materialsFile, ec);
            };
            if (kept.status.ok() && kept.report.exported && picturesThere() && filesThere()) {
                ExportReport again = kept.report;
                again.kept = true;
                again.jobId = report.jobId;
                again.startedAt = report.startedAt;
                again.elapsedMs = since(started);
                again.libraryMade = 0;
                again.libraryReused = 0;
                again.reusedFiles = 0;
                again.reusedTextures = 0;
                for (ExportTextureOutput& texture : again.budget.textures) texture.reused = false;
                for (ExportFileOutput& file : again.fileOutputs) file.reused = false;
                std::error_code listing;
                for (fs::directory_iterator it(exportDir, listing), end; !listing && it != end; it.increment(listing)) {
                    const std::string name = pathToUtf8(it->path().filename());
                    if (name.size() > kLibraryManifestSuffix.size() && name.compare(name.size() - kLibraryManifestSuffix.size(), kLibraryManifestSuffix.size(), kLibraryManifestSuffix) == 0) {
                        again.libraryManifestFile = it->path();
                        std::ifstream manifest(it->path(), std::ios::binary);
                        const Json doc = Json::parse(manifest, nullptr, false);
                        if (doc.is_object() && doc.contains("assets") && doc["assets"].is_array()) again.libraryReused = static_cast<int>(doc["assets"].size());
                    }
                }
                progress(ExportStage::Done);
                return again;
            }
        }
        fs::remove(stampFile, ec);
    }

    // The last good export moves aside while the new files go in, and comes back when the export does not finish.
    ReplacedFiles replaced(exportDir / pathFromUtf8(std::string(kExportStagingFolder) + "-old"));

    const auto finish = [&](bool cleanStaging) {
        if (report.exported) replaced.discard();
        else replaced.restore();
        std::error_code removed;
        if (cleanStaging) fs::remove_all(staging, removed);
        report.elapsedMs = since(started);
        fs::create_directories(exportDir, removed);
        const std::string text = exportReportToJson(report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status written = fileio::writeAtomic(report.reportFile, text); !written.ok() && report.status.ok()) report.status = written;
    };

    const auto prepareStart = std::chrono::steady_clock::now();
    const std::optional<BuiltPlan> builtPlan = readBuiltPlan(request.projectFolder);
    const BuildReportRead built = readBuildReport(request.projectFolder);
    ExportBuildState buildState;
    if (built.status.ok()) {
        buildState.reportFound = true;
        buildState.problems = built.report.problems;
        report.buildFingerprint = built.report.planFingerprint;
        // A failed build leaves the old building.glb, so only the last successful build counts.
        if (builtPlan) report.buildFingerprint = builtPlan->fingerprint;
        else if (!built.report.status.ok()) report.buildFingerprint.clear();
        buildState.planChanged = report.buildFingerprint != report.planFingerprint;
    }
    // A blocked or check only run moves nothing, so its report names the files of the last export that are still there.
    const auto keepLastExport = [&] {
        const ExportReportRead previous = readExportReportIn(exportDir);
        if (!previous.status.ok()) return;
        report.files = previous.report.files;
        report.fileOutputs = previous.report.fileOutputs;
        report.texturesFolder = previous.report.texturesFolder;
        report.materialsFile = previous.report.materialsFile;
        report.textureCount = previous.report.textureCount;
        report.reusedFiles = 0;
        report.reusedTextures = 0;
        report.partSlots = previous.report.partSlots;
        report.lightmapMeshes = previous.report.lightmapMeshes;
        report.lodMeshes = previous.report.lodMeshes;
        report.lodFiles = previous.report.lodFiles;
        report.lodTriangles = previous.report.lodTriangles;
        report.partsData = previous.report.partsData;
        report.partsPlacements = previous.report.partsPlacements;
        report.partsAssets = previous.report.partsAssets;
        report.assemblyFile = previous.report.assemblyFile;
        report.linkBundleFile = previous.report.linkBundleFile;
        report.exteriorFile = previous.report.exteriorFile;
        report.exteriorData = previous.report.exteriorData;
        report.exteriorTriangles = previous.report.exteriorTriangles;
        report.exteriorBackPlanes = previous.report.exteriorBackPlanes;
        report.interiorSplit = previous.report.interiorSplit;
        report.interiors = previous.report.interiors;
        report.roomColour = previous.report.roomColour;
        report.shellOnly = previous.report.shellOnly;
        const bool asked = report.kit.asked;
        const std::string skipped = report.kit.skipped;
        report.kit = previous.report.kit;
        report.kit.asked = asked;
        report.kit.skipped = skipped;
    };
    const auto blocked = [](const std::string& names) {
        return fail(ErrorCode::QualityFailed, "The export was blocked because these checks failed: " + names +
                                                  ". Nothing in the export folder was changed. The findings are in the export report: run \"plynth export report\" to read them.");
    };
    // What is wrong with the build is known before any work, so an export it blocks stops here instead of after minutes.
    if (request.settings.write && !request.settings.force) {
        std::vector<QualityCheckResult> first{buildCurrentCheck(buildState), buildCompleteCheck(buildState)};
        if (link && !request.library) softenNoLibraryChecks(first);
        std::string names;
        for (const QualityCheckResult& c : first) {
            if (c.status == QualityStatus::Fail) names += (names.empty() ? "" : ", ") + c.name;
        }
        if (!names.empty()) {
            report.checks = std::move(first);
            keepLastExport();
            report.status = blocked(names);
            finish(false);
            return report;
        }
    }
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec || !fs::is_directory(staging)) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(staging) + " could not be created.");
        finish(false);
        return report;
    }
    state.staging = staging;
    state.work = build / pathFromUtf8(kExportWorkFolder);
    // An export asked to reuse nothing forgets the work earlier ones kept.
    if (!request.reuse) fs::remove_all(state.work / "kept", ec);
    state.outputRoot = exportDir;
    state.library = request.library;
    std::optional<Project> builtProject;
    if (builtPlan) {
        builtProject = request.project;
        builtProject->plan = builtPlan->plan;
        state.built = &*builtProject;
    }
    state.facts.write = request.settings.write;
    state.bundleSettings.nanite = request.settings.shaping.nanite;
    const bool reusing = request.settings.write && request.reuse;
    const FileMarks picturesBefore = reusing ? fileMarks(exportDir / "Textures") : FileMarks{};

    // The modular kit of an Unreal send, when the link's options ask for it.
    report.kit.asked = link && request.kit;
    if (report.kit.asked && state.shellOnly) {
        report.kit.skipped = "A shell only building has no modular kit, as the kit's pieces carry their inside faces.";
    } else if (report.kit.asked && request.settings.write) {
        Project boundsSource = request.project;
        if (builtPlan) boundsSource.plan = builtPlan->plan;
        NativeKitPlan planned = planNativeKit(boundsSource, request.library);
        report.kit.skipped = planned.skipped;
        if (planned.kit) {
            const BuildSettings kitBuild;
            state.kit = std::move(planned.kit);
            state.kitOptions.bevelWidth = lookBevelWidth(request.project.settings.look, kitBuild.bevelWidth);
            state.kitOptions.narrowestBevel = request.project.settings.look.bevel ? kMinLookBevel : 0.0;
            state.kitOptions.bevelSegments = kitBuild.bevelSegments;
            state.kitOptions.weightedNormals = request.project.settings.look.weightedNormals;
            state.kitOptions.mergeParts = request.settings.shaping.mergeParts;
            state.projectName = request.project.settings.name;
        }
    }

    GlbReadOptions readOptions;
    readOptions.imageFolder = build / "export_work" / "images";
    // The plans the lights and the far version follow are worked out while the building is read.
    const bool wantsFar = request.project.settings.budget.farProxy.enabledFor(link) && request.settings.write;
    std::optional<SendLights> lights;
    FarPlan farPlan;
    std::optional<BuildPlan> slotPlan;
    GlbRead read;
    tbb::parallel_invoke([&] { read = readBuiltGlb(glbFile, readOptions, state.work / "kept" / "texture_hashes.bin"); },
                         [&] { if (link) lights = sendLights(request, builtPlan); },
                         [&] { if (wantsFar) farPlan = makeFarPlan(request.project, request.library); },
                         [&] { if (state.built) slotPlan = makeBuildPlan(*state.built, BuildAssetSource{}); });
    if (slotPlan) state.builtPlan = &*slotPlan;
    if (!read.status.ok()) {
        report.status = read.status;
        finish(true);
        return report;
    }
    report.steps.push_back(BuildStepTime{"prepare", since(prepareStart)});
    state.steps = report.steps;

    // The steps of the export phase, in order. They write into the staging folder through the state.
    NativeBuildInput input;
    input.project = &request.project;
    input.library = request.library;
    NativeBuildContext context;
    // A furnished building holds a gigabyte of meshes, which one thread takes a while to free.
    struct FreeMeshes {
        NativeScene& scene;
        ~FreeMeshes() { tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) { scene.meshes[m] = NativeMesh{}; }); }
    } freeMeshes{context.scene};
    context.input = &input;
    context.scene = std::move(read.scene);
    // An Unreal send's lights follow the light plan: the link's shadows per room or the project's light budget.
    if (link) applyLightPlan(context.scene, *lights);
    // A plain export carries no engine prefix on its mesh names.
    if (!link) {
        for (NativeMesh& mesh : context.scene.meshes) {
            if (mesh.name.rfind("SM_", 0) == 0) mesh.name.erase(0, 3);
        }
    }
    context.stop = stop;

    // What the export asks of the LOD and far version steps: the project's quality target and budget, as the Blender
    // export reads them.
    const ExportBudget& budget = request.project.settings.budget;
    NativeExportShaping shown;
    shown.lods = link || state.lods;
    shown.nanite = shaping.nanite;
    shown.lodCount = shaping.lodCount;
    shown.plainLods = !link;
    shown.farBudget = budget.farProxy;
    shown.farBudget.enabled = budget.farProxy.enabledFor(link);
    shown.farMesh = shown.farBudget.enabled;
    shown.stem = context.scene.building.empty() ? exportFileStem(request.project.settings.name) : context.scene.building;
    if (shown.farMesh && request.settings.write) input.plan = farPlan.plan ? &*farPlan.plan : nullptr;
    context.shaping = shown;
    const std::vector<const NativeStep*> steps = nativeSteps(NativePhase::Export);
    {
        const nativeexport::Scope scope(state);
        int index = 0;
        for (const NativeStep* step : steps) {
            ++index;
            BlenderProgress p;
            p.step = std::string(step->id());
            p.index = index;
            p.count = static_cast<int>(steps.size());
            p.message = "Export step " + p.step + ".";
            progress(ExportStage::Building, p);
            if (stop.stop_requested()) {
                report.status = fail(ErrorCode::Cancelled, "The export was stopped.");
                finish(true);
                return report;
            }
            const auto stepStart = std::chrono::steady_clock::now();
            if (!request.settings.write && (step->id() == "write_glb" || step->id() == "link_bundle" || step->id() == "textures")) continue;
            const Status status = step->run(context);
            report.steps.push_back(BuildStepTime{std::string(step->id()), since(stepStart)});
            state.steps = report.steps;
            if (!status.ok()) {
                report.status = status;
                finish(true);
                return report;
            }
        }
    }
    if (link && request.settings.write && state.glassFrame) {
        nativeglass::keepGlassFrame(state.work / "kept" / "glass_frame.bin", context.scene, *state.glassFrame);
    }
    progress(ExportStage::Finishing);
    const NativeScene& scene = context.scene;
    // A send joined the parts since their slots were named, so each slot is listed with the object that holds it now.
    std::map<std::string, std::string> holder;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size()) continue;
        for (const NativeSubmesh& sub : scene.meshes[instance.mesh].submeshes) {
            if (scene.partSlots.count(sub.slot) != 0) holder.emplace(sub.slot, instance.object);
        }
    }
    for (UsedPartSlot& slot : state.partSlots) {
        if (const auto found = holder.find(slot.name); found != holder.end()) slot.object = found->second;
    }
    report.partSlots = state.partSlots;

    NativeCheckParams checkParams;
    checkParams.profile = request.settings.profile;
    checkParams.keptFile = state.work / "kept" / "measures.bin";
    checkParams.wallsLeftOut = state.shellOnly;
    // The walls were built from the plan of the last build, so that plan says where they stand, not an edit made since.
    Project boundsProject = request.project;
    if (builtPlan) boundsProject.plan = builtPlan->plan;
    if (const std::optional<ExportBounds> bounds = expectedWallBounds(boundsProject)) {
        checkParams.wallsMin = std::array<double, 3>{bounds->min.x, bounds->min.y, bounds->min.z};
        checkParams.wallsMax = std::array<double, 3>{bounds->max.x, bounds->max.y, bounds->max.z};
    }
    // The build rounds the walls' upright corners, so a turned wall ends a few millimetres short of the plan's corner. The
    // walls have the width of the last build and the kit the project's, which differ after a change with no build since.
    double rounding = wallRoundingWidth(boundsProject);
    if (builtPlan && builtPlan->wallRounding) rounding = std::max(rounding, *builtPlan->wallRounding);
    if (const std::optional<ExportBounds> bounds = expectedWallBounds(boundsProject, rounding)) {
        checkParams.wallsMinRounded = std::array<double, 3>{bounds->min.x, bounds->min.y, bounds->min.z};
        checkParams.wallsMaxRounded = std::array<double, 3>{bounds->max.x, bounds->max.y, bounds->max.z};
    }
    // A link's far pictures are in the staging folder until the files move; the checks look at them there.
    NativeScene& checked = context.scene;
    std::vector<std::pair<LibraryTexture*, fs::path>> staged;
    if (link) {
        for (NativeMaterial& m : checked.materials) {
            for (LibraryTexture& t : m.textures) {
                std::error_code exists;
                if (t.file.empty() || t.file.parent_path() != exportDir / "Textures") continue;
                const fs::path inStaging = staging / "Textures" / t.file.filename();
                if (fs::exists(inStaging, exists)) {
                    staged.emplace_back(&t, t.file);
                    t.file = inStaging;
                }
            }
        }
    }
    if (!link && !state.groups.empty()) checkParams.groups = &state.groups;
    report.checks = {buildCurrentCheck(buildState), buildCompleteCheck(buildState)};
    for (QualityCheckResult& c : runNativeQualityChecks(scene, checkParams)) report.checks.push_back(std::move(c));
    // The files wait in the staging folder, so one that does not read back right never replaces the last export.
    if (!request.settings.write) {
        report.checks.push_back(skippedFileCheck("fbx_scale", "Written files match", "Nothing was written, so no file was read back."));
    } else if (link) {
        report.checks.push_back(bundleFilesCheck(scene, staging / state.linkBundleFile.filename(), exportDir));
    } else {
        report.checks.push_back(writtenFilesCheck(scene, staging, state.facts.fileInstances));
    }
    if (link) {
        report.checks.push_back(state.kitWritten && state.kit
                                    ? kitCheck(scene, *state.kit, state.kitMerged)
                                    : skippedFileCheck("kit_file", "Modular kit", "There is no kit, so it was not checked."));
        report.checks.push_back(partCollisionCheck(scene));
        if (!request.library) softenNoLibraryChecks(report.checks);
    }
    // What the export holds against the project's budget, and its weight. The budget check only warns.
    NativeBudgetInput measure;
    measure.scene = &scene;
    measure.budget = request.project.settings.budget;
    measure.target = request.project.settings.qualityTarget;
    measure.textureFile = state.textureFile;
    measure.ormSourcePixels = state.ormSourcePixels;
    measure.textureSources = state.textureSources;
    measure.partKindOfMaterial = state.partKindOfMaterial;
    measure.floors = performanceFloorNames(builtPlan ? builtPlan->plan : request.project.plan);
    measure.packedOrm = state.packedOrm;
    measure.ormSavedBytes = state.ormSavedBytes;
    report.budget = measureNativeBudget(measure);
    if (link) report.budget.farOutput = state.farOutput;
    report.budget.hiddenFacesRemoved = state.hiddenFaces;
    report.budget.hiddenTrianglesRemoved = state.hiddenTriangles;
    if (!state.sheets.empty()) report.budget.sheets = state.sheets;
    report.budget.culledProps = state.facts.culledProps;
    if (link) {
        report.collisionObjects = collisionShapeCount(scene);
        report.budget.noCollision = partsWithoutCollision(scene);
    } else {
        if (const ExportFormat* format = findExportFormat(kGlbFormatId)) report.formatNotes = format->readerNotes(state.embedTextures && !state.picturesBeside);
    }
    if (reusing && link) {
        report.reusedFiles = state.meshesKept;
        report.reusedTextures = markReusedTextures(report.budget, picturesBefore, exportDir / "Textures", staging / "Textures");
    } else if (reusing) {
        report.reusedTextures = markReusedTextures(report.budget, picturesBefore, staging / "Textures", {});
    }
    report.weight = measureNativeWeight(measure, report.budget);
    report.checks.push_back(budgetCheck(report.budget, shaping));
    for (auto& [texture, file] : staged) texture->file = file;
    std::string failedNames;
    for (const QualityCheckResult& c : report.checks) {
        if (c.status != QualityStatus::Fail) continue;
        if (!failedNames.empty()) failedNames += ", ";
        failedNames += c.name;
        if (request.settings.force) report.overridden.push_back(c.id);
    }
    if (!failedNames.empty() && request.settings.write && !request.settings.force) {
        keepLastExport();
        report.status = blocked(failedNames);
        finish(true);
        return report;
    }
    report.objects = static_cast<long long>(scene.instances.size());
    report.triangles = sceneTriangles(scene);

    if (!request.settings.write) {
        keepLastExport();
        finish(true);
        progress(ExportStage::Done);
        return report;
    }

    // The materials file, and for a link the assembly.
    const std::string stem = exportFileStem(request.project.settings.name);
    const std::string materialsName = stem + std::string(kExportMaterialsSuffix);
    {
        std::unique_ptr<MaterialCatalog> catalog;
        if (request.library) {
            Status opened;
            catalog = MaterialCatalog::open(*request.library, opened);
        }
        ExportMaterialSet set = materialSetOf(scene, state, link, catalog.get(), request.library);
        applyLookSettings(set, request.project.settings.look);
        const std::string text = exportMaterialsToJson(set, stem).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status written = fileio::writeAtomic(staging / pathFromUtf8(materialsName), text); !written.ok()) {
            report.status = written;
            finish(true);
            return report;
        }
    }
    std::string assemblyName;
    if (link) {
        if (const Status written = writeLightProfiles(context.scene, request.library, exportDir); !written.ok()) {
            report.status = written;
            finish(true);
            return report;
        }
        std::set<std::string> libraryHashes;
        for (const NativeInstance& inst : scene.instances) {
            if (inst.library && request.library) libraryHashes.insert(scene.meshes[inst.mesh].hash);
        }
        ExportAssembly assembly = nativeSceneToAssembly(scene, [&](const NativeMesh& m) {
            return std::string(libraryHashes.count(m.hash) != 0 ? "Library/" : std::string(kLinkMeshesFolder) + "/") + m.hash + ".glb";
        });
        const ExportBudget& allowed = request.project.settings.budget;
        if (allowed.lights || allowed.shadowLights) assembly.budgets = AssemblyBudgets{allowed.lights, allowed.shadowLights};
        assemblyName = stem + std::string(kExportAssemblySuffix);
        if (const Status written = writeExportAssembly(staging / pathFromUtf8(assemblyName), assembly); !written.ok()) {
            report.status = written;
            finish(true);
            return report;
        }
    }

    // Put the new files in place: the old export's files go to a folder of their own first, so a file another program holds
    // open keeps the whole last export, and the staged files move in.
    const auto park = [&](const fs::path& what) { return replaced.take(what); };
    bool parkedAll = true;
    // A file that came out byte for byte as the last export's stays where it is.
    std::set<fs::path> unchanged;
    for (ExportFileOutput& out : state.files) {
        const fs::path name = pathFromUtf8(out.file);
        if (!reusing || !sameBytes(staging / name, exportDir / name)) continue;
        out.reused = true;
        ++report.reusedFiles;
        unchanged.insert(exportDir / name);
        fs::remove(staging / name, ec);
    }
    if (!link) {
        const ExportReportRead previous = readExportReport(request.projectFolder);
        if (previous.status.ok() && request.outputFolder.empty()) {
            for (const fs::path& old : previous.report.files) {
                if (unchanged.count(old) == 0) parkedAll = parkedAll && park(old);
            }
            parkedAll = parkedAll && park(previous.report.materialsFile);
            parkedAll = parkedAll && park(previous.report.exteriorFile);
            parkedAll = parkedAll && park(previous.report.exteriorData);
            if (previous.report.budget.farOutput) parkedAll = parkedAll && park(exportDir / pathFromUtf8(previous.report.budget.farOutput->file));
            parkedAll = parkedAll && park(previous.report.texturesFolder);
        }
        parkedAll = parkedAll && park(exportDir / "Textures");
    }
    // The kit files of the last export in this folder go too, so a kit switched off leaves no layout behind.
    {
        const ExportReportRead previous = readExportReportIn(exportDir);
        if (previous.status.ok()) {
            parkedAll = parkedAll && park(previous.report.kit.layoutFile);
            parkedAll = parkedAll && park(previous.report.kit.file);
            if (previous.report.interiors) parkedAll = parkedAll && park(previous.report.interiors->file);
        }
        // An engine reads the one room pictures, openings and library file of the link's own folder, so none of an
        // earlier name or switch stays, also when this export has nothing that opens.
        std::vector<fs::path> older;
        std::error_code listing;
        for (fs::directory_iterator it(exportDir, listing), end; link && !listing && it != end; it.increment(listing)) {
            const std::string name = pathToUtf8(it->path().filename());
            if (name.ends_with(kInteriorsFileSuffix) || name.ends_with(kMovingPiecesFileSuffix) || name.ends_with(kLibraryManifestSuffix)) older.push_back(it->path());
        }
        for (const fs::path& file : older) parkedAll = parkedAll && park(file);
        for (const fs::path& file : state.facts.stale) parkedAll = parkedAll && park(file);
    }
    if (!parkedAll) {
        replaced.restore();
        keepLastExport();
        report.status = fail(ErrorCode::CannotWrite, "The files of the last export in " + pathToUtf8(exportDir) +
                                                         " could not be replaced. Another program may have one open.");
        finish(true);
        return report;
    }
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(staging, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
    for (const fs::path& entry : entries) {
        if (!replaced.place(entry, exportDir / entry.filename())) {
            replaced.restore();
            keepLastExport();
            report.status = fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(exportDir / entry.filename()) + " could not be moved into place.");
            finish(true);
            return report;
        }
    }
    for (ExportFileOutput& out : state.files) {
        if (const auto held = state.facts.fileInstances.find(out.file); held != state.facts.fileInstances.end()) {
            out.meshes = exportedMeshes(scene, held->second);
            for (const ExportMeshOutput& mesh : out.meshes) {
                out.slotCount += mesh.slotCount;
                report.lightmapMeshes += state.facts.lightmapped.count(mesh.name) != 0 ? 1 : 0;
            }
        }
        report.files.push_back(exportDir / pathFromUtf8(out.file));
        report.fileOutputs.push_back(out);
    }
    if (link) report.lightmapMeshes = placedMeshCount(scene, state.facts.lightmapped);
    // The gameplay data (a link only) and the license report, written from the plan the build used.
    {
        const ExportOptionsRead optionsRead = readExportOptions(request.projectFolder);
        const bool licensesOn = optionsRead.status.ok() && optionsRead.options.licenses.enabled;
        const fs::path gameplayFile = exportDir / pathFromUtf8(stem + std::string(kGameplayFileSuffix));
        // The game data is about rooms, doors and lamps nobody gets to, so a shell has none.
        report.gameplay.enabled = link && request.gameplay && !state.shellOnly;
        if (report.gameplay.enabled) {
            if (!lights) lights = sendLights(request, builtPlan);
            const GameplayData& data = lights->data;
            const LightBudgetPlan& lightPlan = lights->plan;
            const std::string text = gameplayToJson(data, lightPlan.enabled ? &lightPlan : nullptr).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
            if (const Status written = fileio::writeAtomic(gameplayFile, text); !written.ok()) {
                replaced.restore();
                report.files.clear();
                report.fileOutputs.clear();
                keepLastExport();
                report.status = written;
                finish(true);
                return report;
            }
            report.gameplay.file = gameplayFile;
            report.gameplay.rooms = static_cast<int>(data.rooms.size());
            report.gameplay.doors = static_cast<int>(data.doors.size());
            report.gameplay.lights = static_cast<int>(data.lights.size());
        } else {
            fs::remove(gameplayFile, ec);
        }
        report.licenses.enabled = licensesOn;
        const fs::path licensesJson = exportDir / pathFromUtf8(stem + std::string(kLicensesJsonSuffix));
        const fs::path licensesText = exportDir / pathFromUtf8(stem + std::string(kLicensesTextSuffix));
        if (licensesOn) {
            std::unique_ptr<AssetCatalog> assetCatalog;
            std::unique_ptr<MaterialCatalog> materialCatalog;
            if (request.library) {
                Status opened;
                assetCatalog = AssetCatalog::open(*request.library, opened);
                materialCatalog = MaterialCatalog::open(*request.library, opened);
            }
            const LicenseReportRead licenses = projectLicenseReport(request.projectFolder, request.project.settings.name,
                                                                    assetCatalog.get(), materialCatalog.get());
            if (!licenses.status.ok()) {
                report.licenses.reason = licenses.status.message;
            } else {
                const std::string jsonText = licenseReportToJson(licenses.report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
                const Status a = fileio::writeAtomic(licensesJson, jsonText);
                const Status b = a.ok() ? fileio::writeAtomic(licensesText, licenseReportText(licenses.report)) : a;
                if (!b.ok()) {
                    report.licenses.reason = b.message;
                } else {
                    report.licenses.written = true;
                    report.licenses.jsonFile = licensesJson;
                    report.licenses.textFile = licensesText;
                    report.licenses.items = static_cast<int>(licenses.report.items.size());
                    report.licenses.warnings = static_cast<int>(licenses.report.warnings.size());
                }
            }
        } else {
            fs::remove(licensesJson, ec);
            fs::remove(licensesText, ec);
        }
    }
    report.emptyGroups = state.emptyGroups;
    if (state.plainFar) report.budget.farOutput = state.plainFar;
    report.formatNotes.insert(report.formatNotes.end(), state.notes.begin(), state.notes.end());
    report.embedded = state.embedTextures && !state.picturesBeside;
    report.materialsFile = exportDir / pathFromUtf8(materialsName);
    if (state.textureCount > 0 || state.plainFar || (state.interiors && state.interiors->rooms > 0)) report.texturesFolder = exportDir / "Textures";
    report.textureCount = state.textureCount;
    if (!assemblyName.empty()) report.assemblyFile = exportDir / pathFromUtf8(assemblyName);
    report.linkBundleFile = state.linkBundleFile;
    if (!state.partsFileName.empty()) {
        report.partsData = exportDir / pathFromUtf8(state.partsFileName);
        report.partsPlacements = state.partsPlacements;
        report.partsAssets = placedAssets(scene, lights ? &lights->geometry : nullptr);
    }
    if (state.kitWritten) {
        report.kit.written = true;
        report.kit.bundle = true;
        report.kit.mergedPieces = state.kitMerged;
        report.kit.layoutFile = exportDir / pathFromUtf8(state.kitLayoutName);
        report.kit.pieces = state.kitPieces;
        report.kit.placements = state.kitPlacements;
        report.kit.triangles = state.kitTriangles;
        report.kit.replacesWalls = true;
    }
    if (!state.libraryManifestName.empty()) report.libraryManifestFile = exportDir / pathFromUtf8(state.libraryManifestName);
    report.libraryMade = state.libraryMade;
    report.libraryReused = state.libraryReused;
    if (report.weight) {
        long long bytes = 0;
        std::error_code sizeError;
        for (const fs::path& file : report.files) bytes += static_cast<long long>(fs::file_size(file, sizeError));
        if (!report.texturesFolder.empty()) {
            for (fs::recursive_directory_iterator it(report.texturesFolder, sizeError), end; !sizeError && it != end; it.increment(sizeError)) {
                if (it->is_regular_file(sizeError)) bytes += static_cast<long long>(it->file_size(sizeError));
            }
        }
        report.weight->fileBytes = bytes;
    }
    report.interiorSplit = state.interiorSplit;
    if (state.wantsRoomColour && state.roomColour) {
        // Four places are enough for a colour and keep the report the same from one computer to the next.
        report.roomColour.emplace();
        for (std::size_t c = 0; c < 3; ++c) (*report.roomColour)[c] = std::round(static_cast<double>((*state.roomColour)[c]) * 1e4) / 1e4;
    }
    if (state.interiors) {
        report.interiors = state.interiors;
        if (!report.interiors->file.empty()) report.interiors->file = exportDir / report.interiors->file;
    }
    if (state.shell) {
        report.shellOnly = state.shell;
        std::set<std::size_t> shown;
        for (const NativeInstance& instance : scene.instances) {
            if (instance.group == "far" || instance.mesh >= scene.meshes.size()) continue;
            report.shellOnly->triangles += meshTriangles(scene.meshes[instance.mesh]);
            shown.insert(instance.mesh);
        }
        report.shellOnly->meshes = static_cast<long long>(shown.size());
        std::error_code listing;
        for (fs::directory_iterator it(exportDir / "Textures", listing), end; !listing && it != end; it.increment(listing)) {
            if (it->is_regular_file(listing)) ++report.shellOnly->textures;
        }
    }
    report.budget.ormSavedBytes = state.ormSavedBytes;
    if (!state.exteriorFileName.empty()) {
        report.exteriorFile = exportDir / pathFromUtf8(state.exteriorFileName);
        report.exteriorData = exportDir / pathFromUtf8(state.exteriorDataName);
        report.exteriorTriangles = state.exteriorTriangles;
        report.exteriorBackPlanes = state.exteriorBackPlanes;
    } else if (state.exteriorOnly && link) {
        report.exteriorTriangles = state.exteriorTriangles;
        report.exteriorBackPlanes = state.exteriorBackPlanes;
    }
    report.exported = true;
    finish(true);
    if (!stamp.empty() && report.status.ok()) fileio::writeAtomic(stampFile, stamp + "\n" + (link ? std::string() : exportedFilesMark(report)) + "\n");
    progress(ExportStage::Done);
    return report;
}

}
