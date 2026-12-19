#include "plynth/core/UnrealLink.h"

#include "plynth/core/BudgetChoices.h"
#include "plynth/core/EngineLibrary.h"
#include "plynth/core/EngineSync.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/Kit.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/QualityTargets.h"
#include "plynth/core/Version.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxAssetName = 128;

// Reads an environment variable. Empty when it is not set.
std::wstring environmentText(const wchar_t* name)
{
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, value.data(), size);
    value.resize(got);
    return value;
}

// Lower case copy of a text, for comparing names without case.
std::string lowered(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// True for a letter or digit of plain ASCII.
bool isAsciiAlnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// The text with every character other than a letter, digit or "_" as "_", the way the export names objects.
std::string sanitized(std::string_view text)
{
    std::string out;
    for (const char c : text) out.push_back(isAsciiAlnum(c) || c == '_' ? c : '_');
    return out;
}

// A name cut to the longest an asset name may be.
std::string assetName(std::string name)
{
    if (name.size() > kMaxAssetName) name.resize(kMaxAssetName);
    return name;
}

// True when a name is a valid asset name of the job: letters, digits, "_" and "-", 1 to 128 characters.
bool isAssetName(std::string_view name)
{
    if (name.empty() || name.size() > kMaxAssetName) return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return isAsciiAlnum(c) || c == '_' || c == '-'; });
}

// True when a file name may stand in the job's data or texture lists: letters, digits, "_", "." and "-".
bool isPlainFileName(std::string_view name)
{
    if (name.empty() || std::all_of(name.begin(), name.end(), [](char c) { return c == '.'; })) return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return isAsciiAlnum(c) || c == '_' || c == '-' || c == '.'; });
}

// A group id as the job's pattern needs it: lower case letters, digits and "_", starting with a letter.
std::string jobGroupId(std::string_view id)
{
    std::string out;
    for (const char c : id) {
        const char low = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        out.push_back((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9') || low == '_' ? low : '_');
    }
    if (out.empty() || out[0] < 'a' || out[0] > 'z') out = "g" + out;
    return out;
}

// A folder in the job's form: absolute, UTF-8, forward slashes, no slash at the end.
std::string folderText(const fs::path& folder)
{
    std::error_code ec;
    fs::path absolute = fs::absolute(folder, ec);
    if (ec) absolute = folder;
    std::string text = pathToUtf8(absolute.lexically_normal());
    while (text.size() > 3 && text.back() == '/') text.pop_back();
    return text;
}

// The kit's piece mesh names from its layout file. Empty when the file cannot be read.
std::vector<std::string> kitPieces(const fs::path& layoutFile)
{
    std::vector<std::string> out;
    std::ifstream in(layoutFile, std::ios::binary);
    if (!in) return out;
    const Json layout = Json::parse(in, nullptr, false);
    if (layout.is_discarded() || !layout.is_object() || !layout.contains("pieces") || !layout["pieces"].is_array()) return out;
    for (const Json& piece : layout["pieces"]) {
        if (piece.is_object() && piece.contains("mesh") && piece["mesh"].is_string() && isAssetName(piece["mesh"].get<std::string>())) {
            out.push_back(piece["mesh"].get<std::string>());
        }
    }
    return out;
}

// The job's mesh entry of the outside only version (issue 256), from the data file the worker wrote beside its file; null
// when the export wrote none or its data cannot be read. Its group is "exterior".
Json exteriorEntry(const ExportReport& exported, std::set<std::string>& takenAssets, std::set<std::string>& takenActors)
{
    if (exported.exteriorFile.empty() || exported.exteriorData.empty()) return Json(nullptr);
    const std::string file = pathToUtf8(exported.exteriorFile.filename());
    const std::string stem = pathToUtf8(exported.exteriorFile.stem());
    if (lowered(pathToUtf8(exported.exteriorFile.extension())) != ".fbx" || !isAssetName(stem)) return Json(nullptr);
    std::ifstream in(exported.exteriorData, std::ios::binary);
    if (!in) return Json(nullptr);
    const Json data = Json::parse(in, nullptr, false);
    if (data.is_discarded() || !data.is_object() || !data.contains("meshes") || !data["meshes"].is_array()) return Json(nullptr);
    if (!takenActors.insert(lowered(stem)).second) return Json(nullptr);
    Json assets = Json::array();
    for (const Json& mesh : data["meshes"]) {
        if (!mesh.is_object() || !mesh.contains("name") || !mesh["name"].is_string()) continue;
        const std::string name = mesh["name"].get<std::string>();
        if (!isAssetName(name)) continue;
        const std::string asset = assetName(name);
        if (!takenAssets.insert(lowered(asset)).second) continue;
        const bool translucent = mesh.contains("translucent") && mesh["translucent"].is_boolean() && mesh["translucent"].get<bool>();
        assets.push_back(Json{{"asset", asset}, {"translucent", translucent}});
    }
    if (assets.empty()) return Json(nullptr);
    return Json{{"group", "exterior"}, {"file", file}, {"actor", assetName(stem)}, {"assets", std::move(assets)}};
}

// The file name of an output inside the source folder, when it is there and has a plain name. Empty otherwise.
std::string fileInside(const fs::path& file, const fs::path& folder)
{
    if (file.empty()) return {};
    if (lowered(folderText(file.parent_path())) != lowered(folderText(folder))) return {};
    const std::string name = pathToUtf8(file.filename());
    return isPlainFileName(name) ? name : std::string();
}

// Three numbers as a JSON list.
Json xyz(const Vec3& v)
{
    return Json::array({v.x, v.y, v.z});
}

}

// Finds the folder of the Plynth scripts Unreal runs.
fs::path unrealScriptsFolder()
{
    std::error_code ec;
    const auto holdsScript = [&ec](const fs::path& folder) {
        return !folder.empty() && fs::is_regular_file(folder / pathFromUtf8(kUnrealLinkScript), ec);
    };
    if (const std::wstring env = environmentText(L"PLYNTH_UNREAL_SCRIPTS"); !env.empty()) {
        if (holdsScript(fs::path(env))) return fs::path(env);
    }
    wchar_t program[MAX_PATH];
    const DWORD got = GetModuleFileNameW(nullptr, program, static_cast<DWORD>(std::size(program)));
    if (got > 0 && got < std::size(program)) {
        const fs::path beside = fs::path(program).parent_path() / L"unreal";
        if (holdsScript(beside)) return beside;
    }
#ifdef PLYNTH_SOURCE_UNREAL_DIR
    {
        const fs::path source(PLYNTH_SOURCE_UNREAL_DIR);
        if (holdsScript(source)) return source;
    }
#endif
    return {};
}

// The name of a route in the job.
std::string_view unrealRouteName(UnrealRoute route)
{
    return route == UnrealRoute::LevelInstance ? "level_instance" : "blueprint";
}

// The Blueprint's asset name for a building.
std::string unrealBlueprintName(std::string_view building)
{
    return std::string(kUnrealBlueprintPrefix) + std::string(building);
}

// Gives the building's folder name in Content/Plynth. A name of a folder Plynth keeps there for what every building
// shares gets _Building after it, so the building never mixes its assets with those or removes them with its own.
std::string unrealBuildingName(std::string_view projectName)
{
    const std::string stem = exportFileStem(projectName);
    for (const std::string_view reserved : kUnrealReservedBuildingNames) {
        if (lowered(stem) == lowered(reserved)) return stem + std::string(kUnrealReservedNameSuffix);
    }
    return stem;
}

namespace {

// The job's "library" section (issue 168): null until the building uses shared library items.
Json libraryJob(const EngineDelivery& delivery)
{
    const std::string name = unrealBuildingName(delivery.project.settings.name) + std::string(kLibraryManifestSuffix);
    std::error_code ec;
    if (!isPlainFileName(name) || !fs::is_regular_file(delivery.workFolder / pathFromUtf8(kLinkOutputFolder) / pathFromUtf8(name), ec)) {
        return nullptr;
    }
    return Json{{"content_path", std::string(kUnrealLibraryContentPath)}, {"manifest_file", name}};
}

// The job's mesh entries of the export's group files: the shell's files, or the files of Plynth-made parts.
Json meshList(const ExportReport& exported, const fs::path&, bool parts, std::set<std::string>& takenAssets, std::set<std::string>& takenActors)
{
    Json meshes = Json::array();
    // A native export has no group files. Its building meshes are in the link bundle, which the Plynth Link plugin
    // builds, so they form one entry whose file is the bundle.
    if (exported.engine == BuildEngine::Native && !exported.linkBundleFile.empty()) {
        if (parts) return meshes;
        std::ifstream in(exported.linkBundleFile, std::ios::binary);
        const Json bundle = in ? Json::parse(in, nullptr, false) : Json(nullptr);
        const std::string file = pathToUtf8(exported.linkBundleFile.filename());
        const std::string stem = pathToUtf8(exported.linkBundleFile.stem());
        if (bundle.is_discarded() || !bundle.is_object() || !bundle.contains("meshes") || !bundle["meshes"].is_array()) return meshes;
        // The kit pieces are meshes of the bundle too, but the kit step makes them in the shared kit folder, so they
        // are not the building's own meshes.
        std::set<std::string> kit;
        if (exported.kit.written && exported.kit.bundle) {
            for (const std::string& piece : kitPieces(exported.kit.layoutFile)) kit.insert(lowered(piece));
        }
        Json assets = Json::array();
        for (const Json& mesh : bundle["meshes"]) {
            if (!mesh.is_object() || mesh.contains("library") || !mesh.contains("asset") || !mesh["asset"].is_string()) continue;
            const std::string name = mesh["asset"].get<std::string>();
            if (!isAssetName(name) || kit.count(lowered(name)) != 0 || !takenAssets.insert(lowered(name)).second) continue;
            const bool translucent = mesh.contains("translucent") && mesh["translucent"].is_boolean() && mesh["translucent"].get<bool>();
            assets.push_back(Json{{"asset", name}, {"translucent", translucent}});
        }
        const std::string building = bundle.contains("building") && bundle["building"].is_string() ? bundle["building"].get<std::string>() : stem;
        const std::string actor = assetName(building);
        if (!assets.empty() && takenActors.insert(lowered(actor)).second) {
            meshes.push_back(Json{{"group", "shell"}, {"file", file}, {"actor", actor}, {"assets", std::move(assets)}});
        }
        return meshes;
    }
    for (const ExportFileOutput& file : exported.fileOutputs) {
        if ((file.role == "parts") != parts) continue;
        const fs::path name = pathFromUtf8(file.file);
        const std::string stem = pathToUtf8(name.stem());
        if (lowered(pathToUtf8(name.extension())) != ".fbx" || !isAssetName(stem)) continue;
        if (!takenActors.insert(lowered(stem)).second) continue;
        Json assets = Json::array();
        for (const ExportMeshOutput& mesh : file.meshes) {
            if (!isAssetName(mesh.name)) continue;
            const std::string asset = assetName(mesh.name);
            if (!takenAssets.insert(lowered(asset)).second) continue;
            assets.push_back(Json{{"asset", asset}, {"translucent", mesh.translucent}});
        }
        if (assets.empty()) {
            const std::string asset = assetName("SM_" + sanitized(stem));
            if (!takenAssets.insert(lowered(asset)).second) continue;
            assets.push_back(Json{{"asset", asset}, {"translucent", false}});
        }
        meshes.push_back(Json{{"group", jobGroupId(file.group)}, {"file", file.file}, {"actor", assetName(stem)}, {"assets", std::move(assets)}});
    }
    return meshes;
}

// The job's "parts" section (issue 169): null until the export separates the parts.
Json partsJob(const EngineDelivery& delivery, const fs::path& source, std::set<std::string>& takenAssets, std::set<std::string>& takenActors)
{
    if (!delivery.exported) return nullptr;
    const std::string placements = fileInside(delivery.exported->partsData, source);
    if (placements.empty()) return nullptr;
    return Json{{"placements_file", placements}, {"meshes", meshList(*delivery.exported, source, true, takenAssets, takenActors)}};
}

}

// Makes the job file the script in the editor reads.
// The job's "looks" (issues 245, 253 and 257) from the link's options, or null when every one of them is at its
// default. Far glass is on by default, so a normal send carries looks with only the far glass distance; a link that
// turned far glass off and set nothing else sends none.
Json unrealLooksJson(const EngineLinkOptions& options, const SharedExportOptions& shared)
{
    const bool varied = options.variation != EngineVariation{};
    const bool farGlass = options.farGlassDistance > 0.0;
    if (!varied && options.copyVariations.empty() && !shared.bakeWear && !farGlass && !options.fakeInteriors) return nullptr;
    Json copies = Json::array();
    for (const auto& [label, variation] : options.copyVariations) {
        Json entry = Json::object();
        entry["label"] = label;
        const Json values = engineVariationToJson(variation);
        for (const auto& item : values.items()) entry[item.key()] = item.value();
        copies.push_back(std::move(entry));
    }
    Json looks = Json::object();
    looks["variation"] = varied ? engineVariationToJson(options.variation) : Json(nullptr);
    looks["copies"] = std::move(copies);
    looks["shape_wear"] = shared.bakeWear;
    looks["far_glass"] = farGlass ? Json{{"distance", options.farGlassDistance}} : Json(nullptr);
    looks["fake_interiors"] = options.fakeInteriors;
    return looks;
}

Json makeUnrealJob(const EngineDelivery& delivery, const UnrealJobChecks& checks, const fs::path& resultFile)
{
    const std::string building = unrealBuildingName(delivery.project.settings.name);
    const fs::path source = delivery.workFolder / pathFromUtf8(kLinkOutputFolder);
    const bool pack = delivery.options.packMaterials;
    const ExportReport empty{};
    const ExportReport& exported = delivery.exported ? *delivery.exported : empty;

    Json job = Json::object();
    job["format"] = std::string(kUnrealJobFormat);
    job["version"] = kUnrealJobVersion;
    job["action"] = std::string(engineActionName(delivery.action));
    job["job_id"] = delivery.jobId;
    job["plynth_version"] = std::string(version());
    job["building"] = building;
    job["project_folder"] = folderText(delivery.projectFolder);
    job["content_path"] = std::string(kUnrealContentRoot) + "/" + building;
    job["source_folder"] = folderText(source);
    job["pack_materials"] = pack;
    job["send"] = Json{{"shell", delivery.send.shell}, {"openings", delivery.send.openings}, {"props", delivery.send.props}};
    const auto classOrNull = [](const std::string& path) { return path.empty() ? Json(nullptr) : Json(path); };
    job["blueprint"] = Json{{"name", unrealBlueprintName(building)},
                            {"route", std::string(unrealRouteName(kUnrealRoute))},
                            {"upgrade_old", true},
                            {"classes", Json{{"door", classOrNull(delivery.options.doorClass)},
                                             {"window", classOrNull(delivery.options.windowClass)},
                                             {"light", classOrNull(delivery.options.lightClass)}}},
                            {"type", classOrNull(delivery.options.buildingType)}};
    {
        const std::string assembly = fileInside(exported.assemblyFile, source);
        job["assembly_file"] = assembly.empty() ? Json(nullptr) : Json(assembly);
    }
    job["world"] = Json{{"spatially_loaded", delivery.options.spatiallyLoaded},
                        {"hlod_layer", classOrNull(delivery.options.hlodLayer)}};

    std::set<std::string> takenAssets;
    std::set<std::string> takenActors;
    job["meshes"] = meshList(exported, source, false, takenAssets, takenActors);
    if (Json exterior = exteriorEntry(exported, takenAssets, takenActors); !exterior.is_null()) job["meshes"].push_back(std::move(exterior));

    Json instances = nullptr;
    {
        const std::string file = fileInside(exported.instancesFile, source);
        const std::string placements = fileInside(exported.instancesData, source);
        if (!file.empty() && !placements.empty()) instances = Json{{"file", file}, {"placements_file", placements}};
    }
    job["instances"] = std::move(instances);
    job["library"] = libraryJob(delivery);
    job["parts"] = partsJob(delivery, source, takenAssets, takenActors);

    Json kit = nullptr;
    if (exported.kit.written) {
        kit = Json{{"content_path", std::string(kUnrealKitContentPath)}};
        const std::string file = fileInside(exported.kit.file, source);
        if (exported.kit.bundle) {
            // A native send has no kit file: the pieces are meshes of the link bundle.
            kit["pieces"] = kitPieces(exported.kit.layoutFile);
            kit["bundle"] = true;
        } else if (!file.empty()) {
            kit["file"] = file;
            kit["pieces"] = kitPieces(exported.kit.layoutFile);
        }
    }
    job["kit"] = std::move(kit);

    Json materialsFile = nullptr;
    if (pack) {
        if (const std::string file = fileInside(exported.materialsFile, source); !file.empty()) materialsFile = file;
    }
    job["materials_file"] = std::move(materialsFile);

    Json dataFiles = Json::array();
    for (const fs::path& file : {exported.gameplay.file, exported.licenses.jsonFile, exported.licenses.textFile,
                                 exported.kit.written ? exported.kit.layoutFile : fs::path()}) {
        if (const std::string name = fileInside(file, source); !name.empty()) dataFiles.push_back(name);
    }
    // The file that says where each door leaf and window sash hinges, when the export wrote one.
    std::error_code listing;
    std::error_code sourceWalk;
    for (fs::directory_iterator it(source, sourceWalk), end; !sourceWalk && it != end; it.increment(sourceWalk)) {
        const fs::directory_entry& entry = *it;
        const std::string name = pathToUtf8(entry.path().filename());
        const std::string tail(kOpeningsDataSuffix);
        if (entry.is_regular_file(listing) && name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0) {
            dataFiles.push_back(name);
        }
    }
    job["data_files"] = std::move(dataFiles);
    job["level"] = Json{{"place_actors", true}, {"tag", "Plynth:" + building}, {"starter_level", delivery.options.starterLevel}};
    // The quality target's engine switches, only when the project's target is not the full one.
    if (const QualityTarget* target = findQualityTarget(delivery.project.settings.qualityTarget);
        target && target->id != kFullQualityTarget) {
        job["quality"] = Json{{"target", target->id},
                              {"nanite", target->nanite},
                              {"lod_count", target->lodCount},
                              {"collision", target->collision},
                              {"extras", target->extras}};
    }
    // Issues 249 and 124: the pictures to import with mipmaps and streaming, and the far version of the building. Written
    // only when the export made them, so a job without them is as before.
    Json choices = Json::object();
    if (exported.budget.budget.partTextures.streaming) {
        Json files = Json::array();
        for (const ExportTextureOutput& texture : exported.budget.textures) {
            if (!texture.partKind.empty()) files.push_back(texture.file);
        }
        if (!files.empty()) choices["streaming_textures"] = std::move(files);
    }
    if (exported.budget.farOutput) {
        const ExportFarOutput& farOut = *exported.budget.farOutput;
        const std::string file = fileInside(source / pathFromUtf8(farOut.file), source);
        // An export that gave no swap distance takes the project's: at 0 the far version would draw over the building.
        const double distance = farOut.distance > 0.0 ? farOut.distance : exported.budget.budget.farProxy.distance;
        std::error_code farFound;
        if (!file.empty() && distance > 0.0 && fs::is_regular_file(source / pathFromUtf8(file), farFound)) {
            choices["far_proxy"] = Json{{"file", file},
                                        {"texture", farOut.texture},
                                        {"triangles", farOut.triangles},
                                        {"distance", distance}};
        }
    }
    // Issue 258: the size classes of the project's cull budget, so the editor side gives props without a cull distance
    // of their own the distance of their class. Without the budget the editor side uses Plynth's default classes.
    if (const std::vector<CullClass> classes = cullClasses(exported.budget.budget.cull); !classes.empty()) {
        Json list = Json::array();
        for (const CullClass& c : classes) list.push_back(Json{{"name", c.name}, {"max_side", c.maxSide}, {"distance", c.distance}});
        choices["cull_classes"] = std::move(list);
    }
    if (!choices.empty()) job["export_choices"] = std::move(choices);
    if (Json looks = unrealLooksJson(delivery.options, delivery.shared); !looks.is_null()) job["looks"] = std::move(looks);
    if (!delivery.reuse) job["reuse"] = false;
    // The draw cost switches of the link, each written only when it is not the default.
    if (!delivery.options.nanite) job["nanite"] = false;
    if (!delivery.options.lods) job["lods"] = false;
    if (!delivery.options.cheapSmallProps) job["cheap_small_props"] = false;
    if (!delivery.options.mergeParts) job["merge_parts"] = false;
    if (delivery.options.lightDistance != kDefaultLightDistance) job["light_distance"] = delivery.options.lightDistance;
    // How doors and windows reach the game, each written only when it is not the default: near the player, 30 m.
    if (!delivery.options.openingsNear) job["openings"] = "always";
    if (delivery.options.openingsRadius != kDefaultOpeningsRadius) job["openings_radius"] = delivery.options.openingsRadius;
    if (delivery.options.packedLevel) job["packed_level"] = true;
    // A fixed light scale replaces the editor side's sun rule; without it the lights follow the level's sun or moon.
    if (delivery.options.lightScale) job["light_scale"] = *delivery.options.lightScale;
    job["changed"] = changesToJson(delivery.changes);
    // Issue 242: a remove job names no building files; it only says whether the content folder goes too.
    if (delivery.action == EngineAction::Remove) {
        job.erase("meshes");
        job["remove"] = Json{{"folder", delivery.removeFolder}};
    }
    // Issue 220: a shared clean names no building files either; it only says whether it deletes or just lists.
    if (delivery.action == EngineAction::CleanShared) {
        job.erase("meshes");
        job["clean"] = Json{{"dry_run", !delivery.cleanDelete}};
        if (delivery.cleanDelete && !delivery.cleanOnly.empty()) job["clean"]["only"] = delivery.cleanOnly;
    }

    if (checks.enabled) {
        Json bounds = nullptr;
        if (checks.expectedBounds) bounds = Json{{"min", xyz(checks.expectedBounds->min)}, {"max", xyz(checks.expectedBounds->max)}};
        job["checks"] = Json{{"expected_bounds", std::move(bounds)},
                             {"screenshot", checks.screenshot.empty() ? Json(nullptr) : Json(pathToUtf8(fs::absolute(checks.screenshot)))},
                             {"swap_probe", checks.swapProbe.empty() ? Json(nullptr) : Json(checks.swapProbe)},
                             {"perf", checks.perfSeconds > 0 ? Json{{"seconds", checks.perfSeconds}} : Json(nullptr)}};
    } else {
        job["checks"] = nullptr;
    }
    job["result_file"] = pathToUtf8(fs::absolute(resultFile));
    return job;
}

// Reads the result file the script wrote and checks its form.
UnrealResult readUnrealResult(const Json& json, std::string_view jobId)
{
    UnrealResult result;
    const auto bad = [&](const std::string& where) {
        UnrealResult out;
        out.status = fail(ErrorCode::BadFile, "The Unreal result is not valid: the field " + where + " is missing or has the wrong type.", where);
        return out;
    };
    if (!json.is_object()) return bad("");
    try {
        const auto member = [](const Json& object, const char* key, const std::string& where) -> const Json& {
            if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
            return object[key];
        };
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto array = [&](const Json& object, const char* key, const std::string& where) -> const Json& {
            const Json& v = member(object, key, where);
            if (!v.is_array()) throw std::string(where + "/" + key);
            return v;
        };

        if (text(json, "format", "") != kUnrealResultFormat) throw std::string("/format");
        const Json& resultVersion = member(json, "version", "");
        if (resultVersion != kUnrealResultVersion && resultVersion != 1) throw std::string("/version");
        if (text(json, "job_id", "") != jobId) throw std::string("/job_id");
        const Json& ok = member(json, "ok", "");
        if (!ok.is_boolean()) throw std::string("/ok");
        result.ok = ok.get<bool>();
        const Json& error = member(json, "error", "");
        if (error.is_object()) {
            result.errorCode = text(error, "code", "/error");
            result.errorMessage = text(error, "message", "/error");
        } else if (!error.is_null()) {
            throw std::string("/error");
        }
        if (!result.ok && result.errorCode.empty()) throw std::string("/error");
        result.engineVersion = text(json, "engine_version", "");
        result.projectName = text(json, "project_name", "");
        result.contentPath = text(json, "content_path", "");
        const Json& assets = array(json, "assets", "");
        for (std::size_t i = 0; i < assets.size(); ++i) {
            const std::string where = "/assets/" + std::to_string(i);
            result.assets.push_back({text(assets[i], "path", where), text(assets[i], "kind", where), text(assets[i], "action", where)});
        }
        const Json& actors = array(json, "actors", "");
        for (std::size_t i = 0; i < actors.size(); ++i) {
            const std::string where = "/actors/" + std::to_string(i);
            result.actors.push_back({text(actors[i], "label", where), text(actors[i], "asset", where), text(actors[i], "action", where)});
        }
        if (json.contains("user_slots")) {
            const Json& slots = array(json, "user_slots", "");
            for (std::size_t i = 0; i < slots.size(); ++i) {
                const std::string where = "/user_slots/" + std::to_string(i);
                EngineSlotResult slot{text(slots[i], "mesh", where), text(slots[i], "slot", where), text(slots[i], "material", where),
                                      text(slots[i], "state", where)};
                if (slot.state != "kept" && slot.state != "gone") throw std::string(where + "/state");
                result.userSlots.push_back(std::move(slot));
            }
        }
        if (json.contains("instances")) {
            const Json& placed = json["instances"];
            if (!placed.is_number_integer() || placed.get<long long>() < 0) throw std::string("/instances");
            result.instances = static_cast<int>(placed.get<long long>());
        }
        if (json.contains("shader_permutations")) {
            const Json& used = json["shader_permutations"];
            if (!used.is_number_integer() || used.get<long long>() < 0) throw std::string("/shader_permutations");
            result.shaderPermutations = static_cast<int>(used.get<long long>());
        }
        if (json.contains("blueprint")) result.blueprint = text(json, "blueprint", "");
        for (const auto& [key, field] : {std::pair<const char*, int*>{"components_added", &result.componentsAdded},
                                         std::pair<const char*, int*>{"components_changed", &result.componentsChanged},
                                         std::pair<const char*, int*>{"components_removed", &result.componentsRemoved}}) {
            if (!json.contains(key)) continue;
            if (!json[key].is_number_integer() || json[key].get<long long>() < 0) throw std::string("/") + key;
            *field = static_cast<int>(json[key].get<long long>());
        }
        if (json.contains("old_actors_elsewhere")) {
            for (const Json& level : array(json, "old_actors_elsewhere", "")) {
                if (!level.is_string()) throw std::string("/old_actors_elsewhere");
                result.oldActorsElsewhere.push_back(level.get<std::string>());
            }
        }
        if (json.contains("used_elsewhere")) {
            for (const Json& user : array(json, "used_elsewhere", "")) {
                if (!user.is_string()) throw std::string("/used_elsewhere");
                result.usedElsewhere.push_back(user.get<std::string>());
            }
        }
        if (json.contains("removed")) {
            if (!json["removed"].is_boolean()) throw std::string("/removed");
            result.removed = json["removed"].get<bool>();
        }
        if (json.contains("perf") && !json["perf"].is_null()) {
            const Json& perf = json["perf"];
            if (!perf.is_object() || !perf.contains("frame_ms") || !perf["frame_ms"].is_number() || !perf.contains("memory_mb") ||
                !perf["memory_mb"].is_number()) {
                throw std::string("/perf");
            }
            result.perf = UnrealResult::Perf{perf["frame_ms"].get<double>(), perf["memory_mb"].get<double>()};
        }
        if (json.contains("interior") && !json["interior"].is_null()) {
            const Json& interior = json["interior"];
            if (!interior.is_object() || !interior.contains("blueprint") || !interior["blueprint"].is_string() ||
                !interior.contains("data_layer") || !(interior["data_layer"].is_null() || interior["data_layer"].is_string())) {
                throw std::string("/interior");
            }
            result.interior = UnrealResult::Interior{interior["blueprint"].get<std::string>(),
                                                     interior["data_layer"].is_null() ? std::string() : interior["data_layer"].get<std::string>()};
        }
        if (json.contains("packed") && !json["packed"].is_null()) {
            const Json& packed = json["packed"];
            if (!packed.is_object() || !packed.contains("blueprint") || !packed["blueprint"].is_string() || !packed.contains("level") ||
                !packed["level"].is_string()) {
                throw std::string("/packed");
            }
            result.packed = UnrealResult::Packed{packed["blueprint"].get<std::string>(), packed["level"].get<std::string>()};
        }
        const Json& checks = array(json, "checks", "");
        for (std::size_t i = 0; i < checks.size(); ++i) {
            const std::string where = "/checks/" + std::to_string(i);
            UnrealCheck check{text(checks[i], "id", where), text(checks[i], "status", where), text(checks[i], "message", where)};
            if (check.status != "pass" && check.status != "warning" && check.status != "fail") throw std::string(where + "/status");
            result.checks.push_back(std::move(check));
        }
        if (json.contains("material_not_exact")) {
            const Json& list = array(json, "material_not_exact", "");
            for (std::size_t i = 0; i < list.size(); ++i) {
                const std::string where = "/material_not_exact/" + std::to_string(i);
                EngineNotExact entry;
                entry.material = text(list[i], "material", where);
                for (const Json& f : array(list[i], "features", where)) {
                    if (!f.is_string()) throw std::string(where + "/features");
                    entry.features.push_back(f.get<std::string>());
                }
                result.materialNotExact.push_back(std::move(entry));
            }
        }
        const Json& screenshot = member(json, "screenshot", "");
        if (screenshot.is_string()) result.screenshot = pathFromUtf8(screenshot.get<std::string>());
        else if (!screenshot.is_null()) throw std::string("/screenshot");
        const Json& ms = member(json, "ms", "");
        if (!ms.is_number_integer() || ms.get<long long>() < 0) throw std::string("/ms");
        result.ms = ms.get<long long>();
    } catch (const std::string& where) {
        return bad(where);
    }
    return result;
}

// Finds the Unreal Editor programs of an install folder.
UnrealInstall unrealInstallAt(const fs::path& root)
{
    UnrealInstall install;
    install.root = root;
    const fs::path binaries = root / L"Engine" / L"Binaries" / L"Win64";
    std::error_code ec;
    if (fs::is_regular_file(binaries / L"UnrealEditor-Cmd.exe", ec)) install.editorCmd = binaries / L"UnrealEditor-Cmd.exe";
    if (fs::is_regular_file(binaries / L"UnrealEditor.exe", ec)) install.editor = binaries / L"UnrealEditor.exe";
    return install;
}

}
