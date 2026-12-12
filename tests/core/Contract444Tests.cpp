#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/EngineLibrary.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportMaterials.h>
#include <plynth/core/LibraryRef.h>
#include <plynth/core/MaterialDescription.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/AssetJobs.h>
#include <plynth/core/catalog/Importer.h>
#include <plynth/core/catalog/MaterialImport.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/catalog/MaterialJobs.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Gives a job or file as the non ordered JSON the schema checker takes.
nlohmann::json plain(const Json& json)
{
    return nlohmann::json::parse(json.dump());
}

// Writes a text file, making its folder.
void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// One map of a worker result.
Json mapJson(const std::string& file)
{
    return Json{{"file", file}, {"from", "file"}, {"detail", "source.png"}};
}

// A map that is not there.
Json noMapJson()
{
    return Json{{"file", nullptr}, {"from", "none"}, {"detail", ""}};
}

// The six maps of a material of a worker result.
Json sixMapsJson(const std::string& key)
{
    Json maps = Json::object();
    for (const char* name : {"base_color", "normal", "roughness", "metallic"}) {
        maps[name] = mapJson("textures/maps/" + key + "/" + name + ".png");
    }
    maps["opacity"] = noMapJson();
    maps["occlusion"] = noMapJson();
    return maps;
}

// A cleanup_asset result with one material that has the extra channels and the look check.
Json cleanupResult(const std::string& jobId)
{
    Json maps = sixMapsJson("screen");
    maps["emission"] = mapJson("textures/maps/screen/emission.png");
    maps["coat_normal"] = mapJson("textures/maps/screen/coat_normal.png");
    Json preview = sixMapsJson("screen");
    preview["emission"] = mapJson("textures/maps/screen/emission.png");
    Json entry = Json{{"name", "Screen"}, {"maps", maps}, {"preview_maps", preview}};
    entry["surface"] = Json{{"emission_strength", 8.0}};
    entry["not_exact"] = Json::array({"thin_film"});
    Json output = Json::object();
    output["blend_file"] = "asset.blend";
    output["fbx_file"] = "asset.fbx";
    output["picked_file"] = nullptr;
    output["size"] = Json{{"width", 1.0}, {"depth", 0.2}, {"height", 0.6}};
    output["triangles"] = 120;
    output["objects"] = 1;
    output["materials"] = Json::array({"Screen"});
    output["textures"] = Json::array({"textures/maps/screen/base_color.png"});
    output["missing_textures"] = Json::array();
    output["material_maps"] = Json::array({entry});
    output["look"] = Json{{"difference", 3.5}, {"flagged", true}};
    output["thumbnail"] = Json{{"file", "thumb.png"}, {"engine", "eevee"}, {"error", nullptr}};
    return Json{{"format", "plynth-blender-result"}, {"version", 1}, {"task", "cleanup_asset"}, {"job_id", jobId},
                {"ok", true}, {"error", nullptr}, {"blender_version", "5.2.0"}, {"warnings", Json::array()},
                {"elapsed_ms", 10}, {"output", output}};
}

// A catalog material with a few extra channels and their numbers.
MaterialInfo materialInfo(bool extras)
{
    MaterialInfo info;
    info.id = "red_brick";
    info.name = "Red brick";
    info.groups = {"wall"};
    info.tags = {"brick"};
    info.materialClass = MaterialClass::Brick;
    info.license = "own_work";
    info.source = {"texture_set", "red_brick", *parseSessionTime("2026-11-21T10:00:00Z")};
    info.tileSize = {1.2, 0.6};
    info.maps.baseColor = {"textures/base_color.png", MapOrigin::File, "diff.png"};
    info.maps.normal = {"textures/normal.png", MapOrigin::File, "nor_gl.png"};
    info.maps.roughness = {"textures/roughness.png", MapOrigin::Baked, ""};
    info.maps.metallic = {"textures/metallic.png", MapOrigin::Value, "0"};
    if (extras) {
        info.maps.emission = {"textures/emission.png", MapOrigin::File, "glow.png"};
        info.maps.height = {"textures/height.png", MapOrigin::Baked, ""};
        info.maps.transmission = {"textures/transmission.png", MapOrigin::Value, "0.9"};
        info.maps.subsurfaceRadius = {"textures/subsurface_radius.png", MapOrigin::File, "sss.png"};
        info.maps.coat = {"textures/coat.png", MapOrigin::Value, "1"};
        info.maps.coatNormal = {"textures/coat_normal.png", MapOrigin::File, "coat_n.png"};
        info.maps.surface.emissionStrength = 25.0;
        info.maps.surface.heightScale = 0.02;
        info.maps.surface.heightMidlevel = 0.4;
        info.maps.surface.displacement = "both";
        info.maps.surface.ior = 1.33;
        info.maps.surface.subsurfaceScale = 0.05;
        info.maps.surface.coatIor = 1.6;
        info.notExact = {"anisotropy", "thin_film"};
    }
    info.textureSize = {1024, 512};
    info.files = {4096, *parseSessionTime("2026-11-21T10:00:05Z")};
    info.thumbnail.rendered = true;
    info.thumbnail.engine = "eevee";
    info.thumbnail.renderedAt = *parseSessionTime("2026-11-21T10:00:07Z");
    info.blenderVersion = "5.2.0";
    return info;
}

// An asset with one material, with the extra channels when asked.
AssetInfo assetInfo(bool extras)
{
    AssetInfo info;
    info.id = "tv";
    info.name = "TV";
    info.license = "cc0";
    info.source = {"local_file", "tv.blend", *parseSessionTime("2026-11-21T10:00:00Z")};
    info.size = {1.0, 0.2, 0.6};
    info.triangles = 120;
    info.objects = 1;
    info.materials = {"Screen"};
    info.textures = {"textures/maps/screen/base_color.png"};
    AssetMaterial material;
    material.name = "Screen";
    for (const MapChannel channel : {MapChannel::BaseColor, MapChannel::Normal, MapChannel::Roughness, MapChannel::Metallic}) {
        const MaterialMap map{"textures/maps/screen/" + std::string(mapChannelName(channel)) + ".png", MapOrigin::File, "src.png"};
        materialMap(material.maps, channel) = map;
        materialMap(material.previewMaps, channel) = map;
    }
    if (extras) {
        material.maps.emission = {"textures/maps/screen/emission.png", MapOrigin::File, "glow.png"};
        material.previewMaps.emission = {"textures/preview/screen_emission.png", MapOrigin::File, "glow.png"};
        material.maps.height = {"textures/maps/screen/height.png", MapOrigin::Baked, ""};
        material.previewMaps.height = material.maps.height;
        material.maps.surface.emissionStrength = 12.0;
        material.maps.surface.heightScale = 0.01;
        material.maps.surface.displacement = "displacement";
        material.notExact = {"anisotropy"};
    }
    info.materialMaps = {material};
    info.blendBytes = 4096;
    info.blendModified = *parseSessionTime("2026-11-21T10:00:05Z");
    info.thumbnail.rendered = true;
    info.thumbnail.engine = "eevee";
    info.thumbnail.renderedAt = *parseSessionTime("2026-11-21T10:00:07Z");
    info.blenderVersion = "5.2.0";
    return info;
}

// The export materials set of one glass material, with extra textures when asked.
ExportMaterialSet exportSet(bool extras)
{
    ExportMaterial m;
    m.key = "Glass_Pane";
    m.name = "Glass pane";
    m.materialClass = MaterialClass::Glass;
    m.blend = MaterialBlend::Translucent;
    m.twoSided = true;
    m.textures[0] = "Textures/T_Glass_Pane_BaseColor.png";
    if (extras) {
        m.extraTextures[MapChannel::Emission] = "Textures/T_Glass_Pane_Emission.png";
        m.extraTextures[MapChannel::Transmission] = "Textures/T_Glass_Pane_Transmission.png";
        m.extraTextures[MapChannel::Height] = "Textures/T_Glass_Pane_Height.png";
        MaterialSurface surface;
        surface.emissionStrength = 3.0;
        surface.heightScale = 0.01;
        surface.ior = 1.45;
        m.surfaceValues = surface;
        m.library = LibraryRef{LibraryEntryKind::Material, "glass_pane", "0123456789abcdef"};
        m.textureHashes = {{"base_color", "00112233445566ff"}, {"emission", "ffeeddccbbaa9988"}};
    }
    ExportMaterialSet set;
    set.materials = {m};
    return set;
}

}

TEST_CASE("the map channels keep the six and add the thirteen extra ones", "[core][contract444][json]")
{
    CHECK(allMapChannels().size() == 6);
    CHECK(extraMapChannels().size() == 13);
    for (const MapChannel channel : allMapChannels()) {
        CHECK(isBaseMapChannel(channel));
        CHECK(mapChannelFromName(mapChannelName(channel)) == channel);
    }
    for (const MapChannel channel : extraMapChannels()) {
        CHECK_FALSE(isBaseMapChannel(channel));
        CHECK_FALSE(mapChannelName(channel).empty());
        CHECK(mapChannelFromName(mapChannelName(channel)) == channel);
    }
    CHECK(mapChannelName(MapChannel::SubsurfaceRadius) == "subsurface_radius");
    CHECK(mapChannelName(MapChannel::CoatNormal) == "coat_normal");
    CHECK_FALSE(mapChannelFromName("anisotropy").has_value());

    MaterialMaps maps;
    CHECK_FALSE(hasExtraMaps(maps));
    materialMap(maps, MapChannel::Sheen) = {"textures/sheen.png", MapOrigin::Value, "0.3"};
    CHECK(hasExtraMaps(maps));
    CHECK(MaterialSurface{} == MaterialSurface{});
    CHECK(MaterialSurface{}.displacement == "bump");
    CHECK(MaterialSurface{}.heightMidlevel == 0.5);
}

TEST_CASE("a material info with the extra channels round trips and fits its schema", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-material");
    const fs::path file = tmp.path() / "red_brick" / "info.json";
    const MaterialInfo info = materialInfo(true);
    requireOk(writeMaterialInfo(file, info));
    const MaterialInfoRead read = readMaterialInfo(file, "red_brick");
    requireOk(read.status);
    CHECK(read.info == info);
    const nlohmann::json json = nlohmann::json::parse(readTextFile(file));
    INFO(schemaProblem("material-info.schema.json", json));
    CHECK(schemaProblem("material-info.schema.json", json).empty());
    CHECK(json["maps"].contains("emission"));
    CHECK(json["surface"]["displacement"] == "both");
    CHECK(json["surface"]["ior"] == 1.33);
    CHECK(json["not_exact"].size() == 2);
}

TEST_CASE("a material info without extra channels is written as before", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-material-plain");
    const fs::path file = tmp.path() / "red_brick" / "info.json";
    requireOk(writeMaterialInfo(file, materialInfo(false)));
    const nlohmann::json json = nlohmann::json::parse(readTextFile(file));
    CHECK(json["maps"].size() == 6);
    CHECK_FALSE(json.contains("surface"));
    CHECK_FALSE(json.contains("not_exact"));
    CHECK(schemaProblem("material-info.schema.json", json).empty());
    requireOk(readMaterialInfo(file, "red_brick").status);
}

TEST_CASE("an extra map file that is not named for its channel is refused", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-material-bad");
    const fs::path file = tmp.path() / "red_brick" / "info.json";
    requireOk(writeMaterialInfo(file, materialInfo(true)));
    nlohmann::json json = nlohmann::json::parse(readTextFile(file));
    json["maps"]["emission"]["file"] = "textures/glow.png";
    writeText(file, json.dump(2));
    CHECK(readMaterialInfo(file, "red_brick").status.code == ErrorCode::BadFile);

    json["maps"]["emission"]["file"] = "textures/emission.png";
    json["surface"]["displacement"] = "sideways";
    writeText(file, json.dump(2));
    CHECK(readMaterialInfo(file, "red_brick").status.code == ErrorCode::BadFile);
}

TEST_CASE("an asset info with the extra channels round trips and fits its schema", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-asset");
    const fs::path file = tmp.path() / "tv" / "info.json";
    const AssetInfo info = assetInfo(true);
    requireOk(writeAssetInfo(file, info));
    const AssetInfoRead read = readAssetInfo(file, "tv");
    requireOk(read.status);
    CHECK(read.info == info);
    const nlohmann::json json = nlohmann::json::parse(readTextFile(file));
    INFO(schemaProblem("asset-info.schema.json", json));
    CHECK(schemaProblem("asset-info.schema.json", json).empty());
    const nlohmann::json& entry = json["material_maps"][0];
    CHECK(entry["maps"].contains("emission"));
    CHECK(entry["preview_maps"].contains("emission"));
    CHECK(entry["surface"]["emission_strength"] == 12.0);
    CHECK(entry["surface"]["displacement"] == "displacement");
    CHECK(entry["not_exact"][0] == "anisotropy");
}

TEST_CASE("an asset info without extra channels is written as before", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-asset-plain");
    const fs::path file = tmp.path() / "tv" / "info.json";
    requireOk(writeAssetInfo(file, assetInfo(false)));
    const nlohmann::json json = nlohmann::json::parse(readTextFile(file));
    const nlohmann::json& entry = json["material_maps"][0];
    CHECK(entry["maps"].size() == 6);
    CHECK(entry["preview_maps"].size() == 6);
    CHECK_FALSE(entry.contains("surface"));
    CHECK_FALSE(entry.contains("not_exact"));
    CHECK(schemaProblem("asset-info.schema.json", json).empty());
    requireOk(readAssetInfo(file, "tv").status);
}

TEST_CASE("the cleanup job names the neutral missing image rule only when asked", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-cleanup-job");
    CleanupJob cleanup;
    cleanup.sourceFile = tmp.path() / "tv.blend";
    cleanup.format = "blend";
    cleanup.assetId = "tv";
    cleanup.outputFolder = tmp.path() / "item";
    const fs::path result = tmp.path() / "result.json";
    const Json plainJob = makeCleanupJob(cleanup, "tv-1a2b3c4d", result);
    CHECK_FALSE(plainJob["params"].contains("missing_images"));
    CHECK(schemaProblem("blender-job.schema.json", plain(plainJob)).empty());
    cleanup.allowMissingImages = true;
    const Json anyway = makeCleanupJob(cleanup, "tv-1a2b3c4d", result);
    CHECK(anyway["params"]["missing_images"] == "neutral");
    INFO(schemaProblem("blender-job.schema.json", plain(anyway)));
    CHECK(schemaProblem("blender-job.schema.json", plain(anyway)).empty());

    MaterialCleanupJob material;
    material.workerSource = "blend";
    material.path = tmp.path() / "m.blend";
    material.outputFolder = tmp.path() / "item";
    CHECK_FALSE(makeMaterialCleanupJob(material, "mat-1a2b3c4d", result)["params"].contains("missing_images"));
    material.allowMissingImages = true;
    const Json materialJob = makeMaterialCleanupJob(material, "mat-1a2b3c4d", result);
    CHECK(materialJob["params"]["missing_images"] == "neutral");
    INFO(schemaProblem("blender-job.schema.json", plain(materialJob)));
    CHECK(schemaProblem("blender-job.schema.json", plain(materialJob)).empty());
}

TEST_CASE("a cleanup result with the extra channels, numbers and look check is read", "[core][contract444][json]")
{
    const Json result = cleanupResult("tv-00000001");
    INFO(schemaProblem("blender-result.schema.json", plain(result)));
    CHECK(schemaProblem("blender-result.schema.json", plain(result)).empty());
    const AssetJobOutput out = readCleanupResult(result, "tv-00000001");
    requireOk(out.header.status);
    REQUIRE(out.materialMaps.size() == 1);
    const AssetMaterial& material = out.materialMaps[0];
    CHECK(material.maps.emission.origin == MapOrigin::File);
    CHECK(material.maps.coatNormal.file == "textures/maps/screen/coat_normal.png");
    CHECK(material.previewMaps.emission.file == "textures/maps/screen/emission.png");
    CHECK(material.previewMaps.coatNormal.origin == MapOrigin::None);
    CHECK(material.maps.surface.emissionStrength == 8.0);
    REQUIRE(material.notExact.size() == 1);
    CHECK(material.notExact[0] == "thin_film");
    REQUIRE(out.look.has_value());
    CHECK(out.look->difference == 3.5);
    CHECK(out.look->flagged);

    Json plainResult = result;
    plainResult["output"].erase("look");
    plainResult["output"]["material_maps"][0].erase("surface");
    plainResult["output"]["material_maps"][0].erase("not_exact");
    const AssetJobOutput bare = readCleanupResult(plainResult, "tv-00000001");
    requireOk(bare.header.status);
    CHECK_FALSE(bare.look.has_value());
    CHECK(bare.materialMaps[0].notExact.empty());

    Json bad = result;
    bad["output"]["look"]["flagged"] = "yes";
    CHECK(readCleanupResult(bad, "tv-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("the images_missing error and its warnings fit the result schema", "[core][contract444][json]")
{
    Json failed = Json{{"format", "plynth-blender-result"}, {"version", 1}, {"task", "cleanup_asset"},
                       {"job_id", "tv-00000002"}, {"ok", false},
                       {"error", Json{{"code", "images_missing"},
                                      {"message", "Two images could not be found."},
                                      {"details", Json{{"images", Json::array({"9780143104919.jpg", "label.png"})}}}}},
                       {"blender_version", "5.2.0"}, {"warnings", Json::array()}, {"elapsed_ms", 5}, {"output", nullptr}};
    INFO(schemaProblem("blender-result.schema.json", plain(failed)));
    CHECK(schemaProblem("blender-result.schema.json", plain(failed)).empty());
    const BlenderResultHeader header = readBlenderResultHeader(failed, "cleanup_asset", "tv-00000002");
    CHECK(header.status.code == ErrorCode::BlenderFailed);
    CHECK(header.errorCode == "images_missing");
    REQUIRE(header.missingImages.size() == 2);
    CHECK(header.missingImages[0] == "9780143104919.jpg");

    Json warned = cleanupResult("tv-00000003");
    for (const char* code : {"image_missing", "material_not_exact", "look_changed"}) {
        warned["warnings"].push_back(Json{{"code", code}, {"message", "Something."}});
    }
    CHECK(schemaProblem("blender-result.schema.json", plain(warned)).empty());
    CHECK(kComparePictureName == "compare.png");
    CHECK(kLookDifferenceLimit >= 0.0);
}

TEST_CASE("the build job lists the extra maps and their numbers only when there are some", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-build-job");
    const Project project = buildProject();
    BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    REQUIRE_FALSE(plan.assets.empty());
    const Json before = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");

    BuildAssetMaterial glass;
    glass.name = "Glass";
    glass.baseColor = "D:/Library/assets/items/sofa/textures/maps/glass/base_color.png";
    glass.normal = "D:/Library/assets/items/sofa/textures/maps/glass/normal.png";
    glass.roughness = "D:/Library/assets/items/sofa/textures/maps/glass/roughness.png";
    glass.metallic = "D:/Library/assets/items/sofa/textures/maps/glass/metallic.png";
    glass.extraMaps[MapChannel::Emission] = "D:/Library/assets/items/sofa/textures/maps/glass/emission.png";
    glass.extraMaps[MapChannel::Transmission] = "D:/Library/assets/items/sofa/textures/maps/glass/transmission.png";
    glass.surface.emissionStrength = 4.0;
    glass.surface.ior = 1.45;
    glass.surface.heightScale = 0.5; // no height map, so it is not written
    plan.assets[0].materials = {glass};
    BuildMaterial oak;
    oak.id = "oak_planks";
    oak.tileSize = {2.0, 2.0};
    oak.baseColor = "D:/Library/materials/items/oak_planks/textures/base_color.jpg";
    oak.normal = "D:/Library/materials/items/oak_planks/textures/normal.jpg";
    oak.roughness = "D:/Library/materials/items/oak_planks/textures/roughness.jpg";
    oak.metallic = "D:/Library/materials/items/oak_planks/textures/metallic.jpg";
    oak.extraMaps[MapChannel::Height] = "D:/Library/materials/items/oak_planks/textures/height.jpg";
    oak.surface.heightScale = 0.02;
    oak.surface.displacement = "both";
    plan.materials.push_back(oak);
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    INFO(schemaProblem("blender-job.schema.json", plain(job)));
    CHECK(schemaProblem("blender-job.schema.json", plain(job)).empty());

    const Json& entry = job["params"]["assets"][0]["materials"][0];
    CHECK(entry["maps"]["emission"] == "D:/Library/assets/items/sofa/textures/maps/glass/emission.png");
    CHECK(entry["maps"].contains("transmission"));
    CHECK_FALSE(entry["maps"].contains("height"));
    CHECK(entry["surface"]["emission_strength"] == 4.0);
    CHECK(entry["surface"]["ior"] == 1.45);
    CHECK_FALSE(entry["surface"].contains("height_scale"));
    const Json& library = job["params"]["materials"].back();
    CHECK(library["id"] == "oak_planks");
    CHECK(library["maps"].contains("height"));
    CHECK(library["surface"]["displacement"] == "both");

    for (const Json& material : before["params"]["materials"]) {
        CHECK_FALSE(material.contains("surface"));
        CHECK(material["maps"].size() == 6);
    }
    for (const Json& asset : before["params"]["assets"]) {
        for (const Json& material : asset["materials"]) CHECK_FALSE(material.contains("surface"));
    }
}

TEST_CASE("build materials with extra maps are read and a plain file reads as before", "[core][contract444][json]")
{
    plynth::test::TempDir tmp("contract444-built");
    const fs::path folder = buildFolder(tmp.path());
    Json plainEntry = Json{{"name", "Wall"}, {"material", nullptr}, {"surface", "Wall_Inside"},
                           {"maps", Json{{"base_color", "C:/t/a.png"}, {"normal", "C:/t/b.png"}, {"roughness", "C:/t/c.png"},
                                         {"metallic", "C:/t/d.png"}, {"opacity", nullptr}, {"occlusion", nullptr}}},
                           {"alpha_mode", "opaque"}};
    Json glowing = plainEntry;
    glowing["name"] = "Screen";
    glowing["surface"] = nullptr;
    glowing["maps"]["emission"] = "C:/t/e.png";
    glowing["maps"]["height"] = "C:/t/h.png";
    glowing["surface_values"] = Json{{"emission_strength", 6.0}, {"height_scale", 0.03}, {"displacement", "both"}};
    glowing["emission"] = Json{{"colour", Json::array({1.0, 1.0, 1.0})}, {"strength", 6.0}};
    Json file = Json{{"format", "plynth-build-materials"}, {"version", 1}, {"materials", Json::array({plainEntry, glowing})},
                     {"objects", Json::array({Json{{"name", "SM_f1_Walls"}, {"slots", Json::array({"Wall", "Screen"})}}})}};
    INFO(schemaProblem("build-materials.schema.json", plain(file)));
    CHECK(schemaProblem("build-materials.schema.json", plain(file)).empty());
    writeText(folder / pathFromUtf8(kBuildMaterialsFileName), file.dump(2));
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    requireOk(read.status);
    REQUIRE(read.materials.size() == 2);
    CHECK(read.materials[0].extraMaps.empty());
    CHECK(read.materials[0].surfaceValues == MaterialSurface{});
    CHECK(read.materials[1].extraMaps.size() == 2);
    CHECK(read.materials[1].extraMaps.at(MapChannel::Emission) == pathFromUtf8("C:/t/e.png"));
    CHECK(read.materials[1].surfaceValues.emissionStrength == 6.0);
    CHECK(read.materials[1].surfaceValues.heightScale == 0.03);
    CHECK(read.materials[1].surfaceValues.displacement == "both");
    REQUIRE(read.materials[1].emissionColour.has_value());
}

TEST_CASE("describeMaterial picks one surface model and flags what it cannot carry", "[core][contract444][json]")
{
    ExportMaterial plainMaterial;
    plainMaterial.key = "Wall";
    const MaterialDescription none = describeMaterial(plainMaterial);
    CHECK(none.features.empty());
    CHECK(none.depthOff.empty());
    CHECK(none.notCarried.empty());
    CHECK(none.overrides.model == SurfaceModel::Standard);
    CHECK(none.overrides.blend == MaterialBlend::Opaque);

    ExportMaterial paint = plainMaterial;
    paint.blend = MaterialBlend::Masked;
    paint.twoSided = true;
    paint.extraTextures[MapChannel::Coat] = "Textures/T_Wall_Coat.png";
    paint.extraTextures[MapChannel::CoatNormal] = "Textures/T_Wall_CoatNormal.png";
    paint.extraTextures[MapChannel::Sheen] = "Textures/T_Wall_Sheen.png";
    paint.extraTextures[MapChannel::Subsurface] = "Textures/T_Wall_Subsurface.png";
    paint.extraTextures[MapChannel::Height] = "Textures/T_Wall_Height.png";
    paint.extraTextures[MapChannel::SpecularTint] = "Textures/T_Wall_SpecularTint.png";
    const MaterialDescription d = describeMaterial(paint);
    CHECK(d.features == std::vector<MaterialFeature>{MaterialFeature::Subsurface, MaterialFeature::Sheen,
                                                     MaterialFeature::ClearCoat, MaterialFeature::Height,
                                                     MaterialFeature::Specular});
    CHECK(d.depthOff == std::vector<MaterialFeature>{MaterialFeature::Height});
    CHECK(d.overrides.model == SurfaceModel::ClearCoat);
    CHECK(d.overrides.blend == MaterialBlend::Masked);
    CHECK(d.overrides.twoSided);
    CHECK(d.notCarried == std::vector<MaterialFeature>{MaterialFeature::Subsurface, MaterialFeature::Sheen});

    CHECK(surfaceModelName(SurfaceModel::ClearCoat) == "clear_coat");
    CHECK(materialFeatureName(MaterialFeature::ClearCoat) == "clear_coat");
    CHECK(materialFeatureName(MaterialFeature::Emission) == "emission");
}

TEST_CASE("the export materials file writes the new keys only for a material that has them", "[core][contract444][json]")
{
    const Json plainFile = exportMaterialsToJson(exportSet(false), "House");
    INFO(schemaProblem("export-materials.schema.json", plain(plainFile)));
    CHECK(schemaProblem("export-materials.schema.json", plain(plainFile)).empty());
    const Json& plainEntry = plainFile["materials"][0];
    CHECK(plainEntry["textures"].size() == 7);
    for (const char* key : {"surface_values", "description", "library", "texture_hashes"}) CHECK_FALSE(plainEntry.contains(key));

    const Json file = exportMaterialsToJson(exportSet(true), "House");
    INFO(schemaProblem("export-materials.schema.json", plain(file)));
    CHECK(schemaProblem("export-materials.schema.json", plain(file)).empty());
    const Json& entry = file["materials"][0];
    CHECK(entry["textures"]["emission"] == "Textures/T_Glass_Pane_Emission.png");
    CHECK(entry["textures"]["height"] == "Textures/T_Glass_Pane_Height.png");
    CHECK(entry["surface"].is_null());
    CHECK(entry["surface_values"]["emission_strength"] == 3.0);
    CHECK(entry["surface_values"]["ior"] == 1.45);
    CHECK(entry["surface_values"]["height_scale"] == 0.01);
    CHECK(entry["description"]["features"] == Json::array({"emission", "transmission", "height"}));
    CHECK(entry["description"]["depth_off"] == Json::array({"height"}));
    CHECK(entry["description"]["overrides"]["blend"] == "translucent");
    CHECK(entry["description"]["overrides"]["model"] == "standard");
    CHECK(entry["description"]["overrides"]["two_sided"] == true);
    CHECK(entry["library"] == Json{{"kind", "material"}, {"id", "glass_pane"}, {"key", "0123456789abcdef"}});
    CHECK(entry["texture_hashes"]["emission"] == "ffeeddccbbaa9988");
}

TEST_CASE("the library manifest is engine neutral and fits its schema", "[core][contract444][json]")
{
    LibraryExport chair;
    chair.kind = LibraryEntryKind::Asset;
    chair.id = "chair_oak";
    chair.key = "0123456789abcdef";
    chair.folder = fs::path("C:/lib/cache/unreal/assets/chair_oak/0123456789abcdef");
    chair.meshFile = "SM_ChairOak.fbx";
    chair.meshes = {"SM_ChairOak", "SM_ChairOak_Glass"};
    chair.translucent = {false, true};
    chair.triangles = {1200, 40};
    chair.materialsFile = "ChairOak_materials.json";
    LibraryExport oak;
    oak.kind = LibraryEntryKind::Material;
    oak.id = "oak_planks";
    oak.key = "fedcba9876543210";
    oak.folder = fs::path("C:/lib/cache/unreal/materials/oak_planks/fedcba9876543210");
    oak.materialsFile = "OakPlanks_materials.json";
    LibraryTexture texture;
    texture.hash = "00112233445566ff";
    texture.file = fs::path("C:/lib/cache/unreal/assets/chair_oak/0123456789abcdef/Textures/T_ChairOak_BaseColor.png");
    texture.role = "base_color";
    texture.colourSpace = "srgb";
    texture.bits = 8;
    texture.width = 2048;
    texture.height = 2048;

    const Json manifest = libraryManifestToJson({chair, oak}, {texture});
    INFO(schemaProblem("library-manifest.schema.json", plain(manifest)));
    CHECK(schemaProblem("library-manifest.schema.json", plain(manifest)).empty());
    CHECK(manifest["format"] == "plynth-library-manifest");
    CHECK(manifest["version"] == 1);
    REQUIRE(manifest["assets"].size() == 1);
    REQUIRE(manifest["materials"].size() == 1);
    CHECK(manifest["assets"][0]["meshes"][1] == Json{{"name", "SM_ChairOak_Glass"}, {"translucent", true}, {"triangles", 40}});
    CHECK(manifest["materials"][0]["id"] == "oak_planks");
    CHECK(manifest["textures"][0]["colour_space"] == "srgb");
    const std::string text = manifest.dump();
    for (const char* word : {"Unreal", "unreal_", "/Game/", "Nanite", "UCX"}) CHECK(text.find(word) == std::string::npos);
}

TEST_CASE("a library variant has a stable short name", "[core][contract444][json]")
{
    CHECK(libraryVariantName(LibraryAssetVariant{}).empty());
    LibraryAssetVariant hidden;
    hidden.hiddenParts = {"lid"};
    LibraryAssetVariant painted;
    painted.materials = {{"Wood", "oak_planks"}};
    const std::string a = libraryVariantName(hidden);
    const std::string b = libraryVariantName(painted);
    CHECK(a.size() == 6);
    CHECK(b.size() == 6);
    CHECK(a != b);
    CHECK(a == libraryVariantName(hidden));
    CHECK(a.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(libraryEntryKindName(LibraryEntryKind::Asset) == "asset");
    CHECK(libraryEntryKindFromName("material") == LibraryEntryKind::Material);
    CHECK_FALSE(libraryEntryKindFromName("texture").has_value());
}

TEST_CASE("the send part names round trip", "[core][contract444][json]")
{
    for (const EngineSendPart part : {EngineSendPart::All, EngineSendPart::Shell, EngineSendPart::Parts}) {
        CHECK(engineSendPartFromName(engineSendPartName(part)) == part);
    }
    CHECK(engineSendPartName(EngineSendPart::Parts) == "parts");
    CHECK_FALSE(engineSendPartFromName("furniture").has_value());
    EngineLinkRequest request;
    CHECK(request.part == EngineSendPart::All);
    CHECK(request.reuse);
    CHECK(EngineDelivery{}.part == EngineSendPart::All);
}

TEST_CASE("the link report writes parts and library counts only when there are some", "[core][contract444][json]")
{
    EngineLinkReport report;
    report.link = "unreal";
    report.jobId = "link-3f9a07c1";
    const Json bare = engineLinkReportToJson(report);
    CHECK_FALSE(bare.contains("parts"));
    CHECK_FALSE(bare.contains("library_made"));
    CHECK_FALSE(bare.contains("library_reused"));
    CHECK_FALSE(bare.contains("shader_permutations"));

    report.parts = {"shell", "parts"};
    report.libraryMade = 2;
    report.shaderPermutations = 5;
    const Json json = engineLinkReportToJson(report);
    CHECK(json["parts"] == Json::array({"shell", "parts"}));
    CHECK(json["library_made"] == 2);
    CHECK_FALSE(json.contains("library_reused"));
    CHECK(json["shader_permutations"] == 5);

    plynth::test::TempDir tmp("contract444-link-report");
    const fs::path file = linkFolder(tmp.path(), "unreal") / pathFromUtf8(kLinkReportFileName);
    writeText(file, json.dump(2));
    const EngineLinkReportRead read = readEngineLinkReport(tmp.path(), "unreal");
    requireOk(read.status);
    CHECK(read.report.parts == report.parts);
    CHECK(read.report.libraryMade == 2);
    CHECK(read.report.libraryReused == 0);
    CHECK(read.report.shaderPermutations == 5);
}

TEST_CASE("the link report writes the interior entry only when the send split the inside off, and reads it back", "[core][link][interior][json]")
{
    EngineLinkReport report;
    report.link = "unreal";
    report.jobId = "link-3f9a07c1";
    CHECK_FALSE(engineLinkReportToJson(report).contains("interior"));

    report.interior = EngineLinkReport::Interior{"/Game/Plynth/My_Flat/BP_My_Flat_Interior", "/Game/Plynth/DataLayers/DL_Plynth_Interiors"};
    plynth::test::TempDir tmp("link-report-interior");
    const fs::path file = linkFolder(tmp.path(), "unreal") / pathFromUtf8(kLinkReportFileName);
    writeText(file, engineLinkReportToJson(report).dump(2));
    EngineLinkReportRead read = readEngineLinkReport(tmp.path(), "unreal");
    requireOk(read.status);
    CHECK(read.report.interior == report.interior);

    report.interior->dataLayer.clear();
    const Json flat = engineLinkReportToJson(report);
    CHECK(flat["interior"]["data_layer"].is_null());
    writeText(file, flat.dump(2));
    read = readEngineLinkReport(tmp.path(), "unreal");
    requireOk(read.status);
    CHECK(read.report.interior == report.interior);

    Json bad = flat;
    bad["interior"] = Json{{"blueprint", 7}, {"data_layer", nullptr}};
    writeText(file, bad.dump(2));
    CHECK(readEngineLinkReport(tmp.path(), "unreal").status.code == ErrorCode::BadFile);
}

TEST_CASE("the link report lists the materials the engine could not show exactly only when there are some", "[core][contract444][json][materialdescription]")
{
    EngineLinkReport report;
    report.link = "unreal";
    report.jobId = "link-3f9a07c1";
    CHECK_FALSE(engineLinkReportToJson(report).contains("material_not_exact"));

    report.materialNotExact = {{"MI_Velvet", {"sheen", "clear_coat"}}};
    const Json json = engineLinkReportToJson(report);
    CHECK(json["material_not_exact"][0]["material"] == "MI_Velvet");
    CHECK(json["material_not_exact"][0]["features"] == Json::array({"sheen", "clear_coat"}));
    CHECK(schemaProblem("link-report.schema.json", json).empty());

    plynth::test::TempDir tmp("contract444-not-exact");
    const fs::path file = linkFolder(tmp.path(), "unreal") / pathFromUtf8(kLinkReportFileName);
    writeText(file, json.dump(2));
    const EngineLinkReportRead read = readEngineLinkReport(tmp.path(), "unreal");
    requireOk(read.status);
    CHECK(read.report.materialNotExact == report.materialNotExact);
}

TEST_CASE("the build and export reports keep the last result only when they say so", "[core][contract444][json]")
{
    BuildReport build;
    build.jobId = "build-3f9a07c1";
    const Json plainBuild = buildReportToJson(build);
    CHECK_FALSE(plainBuild.contains("kept"));
    CHECK_FALSE(plainBuild.contains("reused_results"));
    build.kept = true;
    build.reusedResults = 4;
    const Json keptBuild = buildReportToJson(build);
    CHECK(keptBuild["kept"] == true);
    CHECK(keptBuild["reused_results"] == 4);

    plynth::test::TempDir tmp("contract444-reports");
    writeText(buildFolder(tmp.path()) / pathFromUtf8(kBuildReportFileName), keptBuild.dump(2));
    const BuildReportRead readBuild = readBuildReport(tmp.path());
    requireOk(readBuild.status);
    CHECK(readBuild.report.kept);
    CHECK(readBuild.report.reusedResults == 4);

    ExportReport exported;
    exported.jobId = "export-3f9a07c1";
    CHECK_FALSE(exportReportToJson(exported).contains("kept"));
    exported.kept = true;
    const Json keptExport = exportReportToJson(exported);
    CHECK(keptExport["kept"] == true);
    writeText(exportFolder(tmp.path()) / pathFromUtf8(kExportReportFileName), keptExport.dump(2));
    const ExportReportRead readExport = readExportReport(tmp.path());
    requireOk(readExport.status);
    CHECK(readExport.report.kept);

    CHECK(BuildRequest{}.reuse);
    CHECK(ExportRequest{}.reuse);
}

TEST_CASE("the import request and outcome carry the missing image switch and lists", "[core][contract444][json]")
{
    CHECK_FALSE(ImportRequest{}.allowMissingImages);
    CHECK_FALSE(MaterialImportRequest{}.allowMissingImages);
    ImportOutcome outcome;
    CHECK(outcome.missingImages.empty());
    CHECK(outcome.comparePicture.empty());
}

TEST_CASE("the link report writes the packed entry only when the send made a packed level, and reads it back", "[core][link][packed][json]")
{
    EngineLinkReport report;
    report.link = "unreal";
    report.jobId = "link-3f9a07c1";
    CHECK_FALSE(engineLinkReportToJson(report).contains("packed"));

    report.packed = EngineLinkReport::Packed{"/Game/Plynth/My_Flat/BPP_My_Flat", "/Game/Plynth/My_Flat/LV_My_Flat_Packed"};
    const Json json = engineLinkReportToJson(report);
    CHECK(schemaProblem("link-report.schema.json", json).empty());
    plynth::test::TempDir tmp("link-report-packed");
    const fs::path file = linkFolder(tmp.path(), "unreal") / pathFromUtf8(kLinkReportFileName);
    writeText(file, json.dump(2));
    const EngineLinkReportRead read = readEngineLinkReport(tmp.path(), "unreal");
    requireOk(read.status);
    CHECK(read.report.packed == report.packed);

    Json bad = json;
    bad["packed"] = Json{{"blueprint", 7}, {"level", "x"}};
    writeText(file, bad.dump(2));
    CHECK(readEngineLinkReport(tmp.path(), "unreal").status.code == ErrorCode::BadFile);
}
