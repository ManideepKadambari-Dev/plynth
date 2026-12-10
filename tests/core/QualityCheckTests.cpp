#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportMaterials.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/QualityCheck.h>
#include <plynth/core/QualityTargets.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace fs = std::filesystem;

namespace {

// A registered target, which every test needs.
const QualityTarget& target(const std::string& id)
{
    const QualityTarget* found = findQualityTarget(id);
    REQUIRE(found != nullptr);
    return *found;
}

// A texture the export wrote at its own size. bytes keeps every picture of a fixture apart.
ExportTextureOutput texture(const std::string& file, int size, long long bytes)
{
    ExportTextureOutput t;
    t.file = file;
    t.width = size;
    t.height = size;
    t.sourceWidth = size;
    t.sourceHeight = size;
    t.bytes = bytes;
    return t;
}

// A library material with a base colour and normal map and its occlusion, roughness and metallic packed.
ExportMaterial packedMaterial(const std::string& key)
{
    ExportMaterial m;
    m.key = key;
    m.material = key;
    m.name = key;
    m.materialClass = MaterialClass::Brick;
    m.textures[0] = "Textures/T_" + key + "_BaseColor.png";
    m.textures[1] = "Textures/T_" + key + "_Normal.png";
    m.ormTexture = "Textures/T_" + key + "_ORM.png";
    return m;
}

// One slot showing a material.
ExportSlot slot(const std::string& name, const std::string& material)
{
    ExportSlot s;
    s.slot = name;
    s.material = material;
    s.base = name;
    return s;
}

// A clean export: an 8K brick and a 4K oak material with every map, ORM packed, two meshes with lightmap UVs.
struct Fixture {
    ExportReport report;
    ExportMaterialSet materials;

    Fixture()
    {
        report.exported = true;
        report.objects = 2;
        report.triangles = 200000;
        report.lightmapMeshes = 2;
        ExportFileOutput file;
        file.group = "building";
        file.file = "Flat.fbx";
        file.slotCount = 5;
        file.meshes = {ExportMeshOutput{"SM_Flat_f1", 3, 120000, false}, ExportMeshOutput{"SM_Flat_f2", 2, 80000, false}};
        report.fileOutputs = {file};
        ExportBudgetReport& b = report.budget;
        b.target = "full";
        b.materials = 2;
        b.slotCount = 5;
        b.maxMeshSlots = 3;
        b.maxSlotsMesh = "SM_Flat_f1";
        b.drawnTriangles = 200000;
        b.uniqueTriangles = 200000;
        b.textures = {texture("T_Brick_BaseColor.png", 8192, 1001), texture("T_Brick_Normal.png", 8192, 1002),
                      texture("T_Brick_ORM.png", 8192, 1003), texture("T_Oak_BaseColor.png", 4096, 1004),
                      texture("T_Oak_Normal.png", 4096, 1005), texture("T_Oak_ORM.png", 4096, 1006)};
        materials.materials = {packedMaterial("Brick"), packedMaterial("Oak")};
        materials.materials[1].materialClass = MaterialClass::Wood;
        materials.slotList = {slot("Floor_f1", "Oak"), slot("Wall_f1", "Brick"), slot("Wall_f2", "Brick"),
                              slot("Wall_f3", "Brick")};
    }

    // Keeps the brick's occlusion and roughness as two separate 8K maps instead of the packed one.
    void separateMaps()
    {
        ExportMaterial& brick = materials.materials[0];
        brick.ormTexture.clear();
        brick.textures[2] = "Textures/T_Brick_Roughness.png";
        brick.textures[5] = "Textures/T_Brick_Occlusion.png";
        std::vector<ExportTextureOutput>& list = report.budget.textures;
        list[2] = texture("T_Brick_Roughness.png", 8192, 1003);
        list.push_back(texture("T_Brick_Occlusion.png", 8192, 1007));
    }

    QualityScore score(const std::string& id) const { return scoreExport(report, materials, target(id)); }
};

// The finding with this code, or null.
const ScoreFinding* findingOf(const QualityScore& score, const std::string& code)
{
    for (const ScoreFinding& f : score.findings) {
        if (f.code == code) return &f;
    }
    return nullptr;
}

// True when the text holds the part.
bool has(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// Writes a text file, making its folder first.
void writeFile(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

}

TEST_CASE("a clean export with 4K and 8K textures scores full marks for the full target", "[core][aaacheck]")
{
    const Fixture f;
    const QualityScore score = f.score("full");
    CHECK(score.target == "full");
    CHECK(score.score == 100);
    REQUIRE(score.findings.size() == 1);
    const ScoreFinding& memory = score.findings[0];
    CHECK(memory.code == "texture_memory");
    CHECK(memory.severity == "info");
    CHECK(has(memory.message, "6 textures, the largest 8192 by 8192"));
    CHECK(has(memory.message, "This target keeps every texture at full size."));
    CHECK(memory.fix.empty());
}

TEST_CASE("4K and 8K textures are never flagged under a target without a cap", "[core][aaacheck]")
{
    Fixture f;
    f.separateMaps();
    for (const std::string id : {"full", "pc_high"}) {
        const QualityScore score = f.score(id);
        INFO(id);
        CHECK(findingOf(score, "texture_over_cap") == nullptr);
        for (const ScoreFinding& finding : score.findings) {
            CHECK_FALSE(has(finding.fix, "smaller"));
            CHECK_FALSE(has(finding.fix, "at most"));
        }
    }
}

TEST_CASE("each target scores the same export by its own numbers", "[core][aaacheck]")
{
    Fixture f;
    f.separateMaps();

    const QualityScore full = f.score("full");
    const ScoreFinding* orm = findingOf(full, "pack_orm");
    REQUIRE(orm != nullptr);
    CHECK(orm->severity == "info");
    CHECK(has(orm->message, "1 material keeps occlusion, roughness and metallic as separate maps: Brick."));
    CHECK(has(orm->message, "Packing them would save about 341 MB of engine memory."));
    CHECK(has(orm->fix, "without loss"));
    CHECK(has(orm->fix, "plynth export --pack-orm"));
    CHECK(full.score == 100);

    const QualityScore pcHigh = f.score("pc_high");
    REQUIRE(findingOf(pcHigh, "pack_orm") != nullptr);
    CHECK(findingOf(pcHigh, "pack_orm")->severity == "warning");
    CHECK(findingOf(pcHigh, "texture_over_cap") == nullptr);
    CHECK(pcHigh.score == 90);
    const ScoreFinding* other = findingOf(pcHigh, "other_target");
    REQUIRE(other != nullptr);
    CHECK(other->severity == "info");
    CHECK(has(other->message, "made for the target Full quality, not PC high"));

    const QualityScore console = f.score("console");
    const ScoreFinding* over = findingOf(console, "texture_over_cap");
    REQUIRE(over != nullptr);
    CHECK(over->severity == "warning");
    CHECK(has(over->message, "4 textures are larger than the target's 4096 cap"));
    CHECK(has(over->message, "T_Brick_BaseColor.png (8192 by 8192)"));
    CHECK_FALSE(has(over->message, "T_Oak"));
    CHECK(has(over->fix, "the library files keep their size"));
    CHECK(console.score == 80);

    const QualityScore mobile = f.score("mobile");
    const ScoreFinding* mobileOver = findingOf(mobile, "texture_over_cap");
    REQUIRE(mobileOver != nullptr);
    CHECK(has(mobileOver->message, "7 textures are larger than the target's 1024 cap"));
    CHECK(has(mobileOver->message, "and 2 more"));
    CHECK(findingOf(mobile, "texture_memory")->message.find("full size") == std::string::npos);
}

TEST_CASE("lossless fixes come before a smaller texture size among the warnings", "[core][aaacheck]")
{
    Fixture f;
    f.separateMaps();
    const QualityScore score = f.score("console");
    std::size_t orm = score.findings.size();
    std::size_t cap = score.findings.size();
    for (std::size_t i = 0; i < score.findings.size(); ++i) {
        if (score.findings[i].code == "pack_orm") orm = i;
        if (score.findings[i].code == "texture_over_cap") cap = i;
    }
    REQUIRE(orm < score.findings.size());
    REQUIRE(cap < score.findings.size());
    CHECK(orm < cap);
}

TEST_CASE("too many materials name the ones on the fewest surfaces and a trim sheet only as a later option", "[core][aaacheck]")
{
    Fixture f;
    f.report.budget.materials = 20;
    const QualityScore fullScore = f.score("full");
    const ScoreFinding* full = findingOf(fullScore, "material_count");
    REQUIRE(full != nullptr);
    CHECK(full->severity == "warning");
    CHECK(full->message == "The building uses 20 materials; the target allows 16.");
    CHECK(has(full->fix, "starting with the ones on the fewest surfaces: Oak, Brick."));
    CHECK(has(full->fix, "Later, a trim sheet"));

    const QualityScore mobileScore = f.score("mobile");
    const ScoreFinding* mobile = findingOf(mobileScore, "material_count");
    REQUIRE(mobile != nullptr);
    CHECK(mobile->severity == "error");
    CHECK(findingOf(f.score("pc_high"), "material_count") == nullptr);
}

TEST_CASE("draw calls are the mesh slots against the target's guide", "[core][aaacheck]")
{
    Fixture f;
    f.report.budget.slotCount = 900;
    f.report.budget.maxMeshSlots = 61;
    const QualityScore fullScore = f.score("full");
    const ScoreFinding* full = findingOf(fullScore, "draw_calls");
    REQUIRE(full != nullptr);
    CHECK(full->severity == "warning");
    CHECK(has(full->message, "900 material slots"));
    CHECK(has(full->message, "the guide for this target is 800."));
    CHECK(has(full->message, "SM_Flat_f1 has the most, 61."));
    const QualityScore mobileScore = f.score("mobile");
    REQUIRE(findingOf(mobileScore, "draw_calls") != nullptr);
    CHECK(findingOf(mobileScore, "draw_calls")->severity == "error");
    CHECK(findingOf(f.score("pc_high"), "draw_calls") == nullptr);

    // A report without the budget measure counts the slots of its files.
    f.report.budget.slotCount = 0;
    f.report.fileOutputs[0].slotCount = 500;
    REQUIRE(findingOf(f.score("mobile"), "draw_calls") != nullptr);
    CHECK(findingOf(f.score("full"), "draw_calls") == nullptr);
}

TEST_CASE("triangles and heavy items follow the target and its Nanite", "[core][aaacheck]")
{
    Fixture f;
    f.report.budget.drawnTriangles = 4000000;
    f.report.budget.items = {ExportItemOutput{"sofa", "asset", 1, false, false, 300000},
                             ExportItemOutput{"chair_oak", "asset", 4, true, false, 160000},
                             ExportItemOutput{"cup", "asset", 6, true, true, 2000}};

    const QualityScore full = f.score("full");
    const ScoreFinding* triangles = findingOf(full, "triangles");
    REQUIRE(triangles != nullptr);
    CHECK(triangles->severity == "warning");
    CHECK(triangles->message == "The export draws 4 million triangles; the target allows 3 million.");
    CHECK(has(triangles->fix, "Nanite keeps the close-up detail"));
    CHECK(has(triangles->fix, "The heaviest items are chair_oak, sofa, cup."));
    const ScoreFinding* heavy = findingOf(full, "heavy_items");
    REQUIRE(heavy != nullptr);
    CHECK(heavy->severity == "warning");
    CHECK(has(heavy->message, "2 items have more than the target's 150 thousand triangles for one placement: "
                              "sofa (300 thousand), chair_oak (160 thousand)."));

    const QualityScore mobile = f.score("mobile");
    REQUIRE(findingOf(mobile, "triangles") != nullptr);
    CHECK(findingOf(mobile, "triangles")->severity == "error");
    CHECK(has(findingOf(mobile, "triangles")->fix, "Distance versions (LODs)"));
    REQUIRE(findingOf(mobile, "heavy_items") != nullptr);
    CHECK(findingOf(mobile, "heavy_items")->severity == "error");

    CHECK(findingOf(f.score("pc_high"), "triangles") == nullptr);
    CHECK(findingOf(f.score("pc_high"), "heavy_items") == nullptr);
}

TEST_CASE("missing maps and neutral looks are found, glass and the light strip are left alone", "[core][aaacheck]")
{
    Fixture f;
    ExportMaterial plaster;
    plaster.key = "Plaster";
    plaster.name = "Plaster";
    plaster.textures[0] = "Textures/T_Plaster_BaseColor.png";
    ExportMaterial glass;
    glass.key = "Glass";
    glass.name = "Glass";
    glass.materialClass = MaterialClass::Glass;
    glass.blend = MaterialBlend::Translucent;
    ExportMaterial strip;
    strip.key = "LightStrip";
    strip.name = "Light strip";
    strip.settings.emissiveColour = std::array<double, 3>{1.0, 0.9, 0.8};
    ExportMaterial neutralWall;
    neutralWall.key = "Neutral_Wall";
    neutralWall.surface = "Wall";
    neutralWall.name = "Neutral wall";
    ExportMaterial neutralGlass = glass;
    neutralGlass.key = "Neutral_Glass";
    neutralGlass.surface = "Glass";
    neutralGlass.name = "Neutral glass";
    f.materials.materials.insert(f.materials.materials.end(), {plaster, glass, strip, neutralWall, neutralGlass});

    const QualityScore score = f.score("full");
    const ScoreFinding* maps = findingOf(score, "missing_pbr_maps");
    REQUIRE(maps != nullptr);
    CHECK(maps->severity == "warning");
    CHECK(maps->message == "1 material misses a map a game material needs: Plaster (normal, roughness).");
    const ScoreFinding* neutral = findingOf(score, "neutral_materials");
    REQUIRE(neutral != nullptr);
    CHECK(neutral->message == "1 surface shows the neutral look and has no textures: Neutral wall.");
    CHECK(has(neutral->fix, "plynth material set"));
    CHECK(score.score == 80);

    // A separate roughness map counts as much as a packed one.
    f.materials.materials[2].textures[1] = "Textures/T_Plaster_Normal.png";
    f.materials.materials[2].textures[2] = "Textures/T_Plaster_Roughness.png";
    CHECK(findingOf(f.score("full"), "missing_pbr_maps") == nullptr);
}

TEST_CASE("meshes without a lightmap UV map are found", "[core][aaacheck]")
{
    Fixture f;
    f.report.lightmapMeshes = 1;
    const QualityScore someScore = f.score("full");
    const ScoreFinding* some = findingOf(someScore, "missing_lightmap_uvs");
    REQUIRE(some != nullptr);
    CHECK(some->severity == "warning");
    CHECK(some->message == "1 of 2 meshes have no lightmap UV map, so an engine cannot bake light on them.");

    f.report.fileOutputs[0].meshes.clear();
    f.report.lightmapMeshes = 0;
    const QualityScore noneScore = f.score("full");
    const ScoreFinding* none = findingOf(noneScore, "missing_lightmap_uvs");
    REQUIRE(none != nullptr);
    CHECK(has(none->message, "made no lightmap UV maps"));

    f.report.lightmapMeshes = 3;
    CHECK(findingOf(f.score("full"), "missing_lightmap_uvs") == nullptr);
}

TEST_CASE("copies of a picture and materials that look the same are named as lossless savings", "[core][aaacheck]")
{
    TempDir temp("aaacheck");
    Fixture f;
    f.report.texturesFolder = temp.path() / "Textures";
    writeFile(f.report.texturesFolder / "T_Tile_BaseColor.png", "one picture");
    writeFile(f.report.texturesFolder / "T_Tile2_BaseColor.png", "one picture");
    writeFile(f.report.texturesFolder / "T_Raw_A.tga", "raw picture a");
    writeFile(f.report.texturesFolder / "T_Raw_B.tga", "raw picture b");
    f.report.budget.textures.push_back(texture("T_Tile_BaseColor.png", 1024, 5555));
    f.report.budget.textures.push_back(texture("T_Tile2_BaseColor.png", 1024, 5555));
    f.report.budget.textures.push_back(texture("T_Raw_A.tga", 1024, 7777));
    f.report.budget.textures.push_back(texture("T_Raw_B.tga", 1024, 7777));
    ExportMaterial copy = f.materials.materials[1];
    copy.key = "Oak_2";
    copy.material = "oak_2";
    copy.name = "Oak copy";
    f.materials.materials.push_back(copy);

    const QualityScore score = f.score("full");
    const ScoreFinding* textures = findingOf(score, "duplicate_textures");
    REQUIRE(textures != nullptr);
    CHECK(textures->severity == "info");
    CHECK(textures->message == "1 texture is a copy of another, byte for byte: "
                               "T_Tile2_BaseColor.png and T_Tile_BaseColor.png.");
    CHECK(has(textures->fix, "changes nothing in the look"));
    const ScoreFinding* shared = findingOf(score, "share_materials");
    REQUIRE(shared != nullptr);
    CHECK(shared->severity == "info");
    CHECK(shared->message == "1 material shows the same maps and values as another: Oak and Oak copy.");
    CHECK(score.score == 100);
}

TEST_CASE("pictures of one size with other bytes are no copies, and pictures not on disk are never named", "[core][aaacheck]")
{
    TempDir temp("aaacheck");
    Fixture f;
    f.report.texturesFolder = temp.path() / "Textures";
    writeFile(f.report.texturesFolder / "T_Tile_BaseColor.png", "picture one");
    writeFile(f.report.texturesFolder / "T_Tile2_BaseColor.png", "picture two");
    writeFile(f.report.texturesFolder / "T_Stone_BaseColor.png", "a third picture");
    writeFile(f.report.texturesFolder / "T_Stone2_BaseColor.png", "a third picture");
    writeFile(f.report.texturesFolder / "T_Stone3_BaseColor.png", "a third picture");
    for (const char* file : {"T_Tile_BaseColor.png", "T_Tile2_BaseColor.png"})
        f.report.budget.textures.push_back(texture(file, 1024, 5555));
    CHECK(findingOf(f.score("full"), "duplicate_textures") == nullptr);

    // Three copies of one picture are two textures too many; a fourth of the same size that is not on disk is left
    // out.
    for (const char* file : {"T_Stone_BaseColor.png", "T_Stone2_BaseColor.png", "T_Stone3_BaseColor.png", "T_Gone.png"})
        f.report.budget.textures.push_back(texture(file, 512, 15));
    const QualityScore score = f.score("full");
    const ScoreFinding* textures = findingOf(score, "duplicate_textures");
    REQUIRE(textures != nullptr);
    CHECK(textures->message == "2 textures are a copy of another, byte for byte: "
                               "T_Stone2_BaseColor.png, T_Stone3_BaseColor.png and T_Stone_BaseColor.png.");

    // Without the Textures folder nothing can be compared, so nothing is named.
    f.report.texturesFolder.clear();
    CHECK(findingOf(f.score("full"), "duplicate_textures") == nullptr);
}

TEST_CASE("materials of flat values miss no maps, a material with a real picture still does", "[core][aaacheck]")
{
    Fixture f;
    ExportMaterial sofa;
    sofa.key = "Sofa_Fabric";
    sofa.asset = "sofa";
    sofa.name = "Fabric";
    sofa.textures[0] = "Textures/Sofa_Fabric_BaseColor.png";
    ExportMaterial lamp;
    lamp.key = "Lamp_Shade";
    lamp.asset = "lamp";
    lamp.name = "Shade";
    ExportMaterial rug;
    rug.key = "Rug_Wool";
    rug.asset = "rug";
    rug.name = "Wool";
    rug.textures[0] = "Textures/Rug_Wool_BaseColor.png";
    rug.textures[1] = "Textures/Rug_Wool_Normal.png";
    f.report.budget.textures.push_back(texture("Sofa_Fabric_BaseColor.png", kConstantMapSize, 74));
    f.report.budget.textures.push_back(texture("Rug_Wool_BaseColor.png", 2048, 9001));
    f.report.budget.textures.push_back(texture("Rug_Wool_Normal.png", kConstantMapSize, 73));
    f.materials.materials.insert(f.materials.materials.end(), {sofa, lamp, rug});

    const QualityScore first = f.score("full");
    const ScoreFinding* maps = findingOf(first, "missing_pbr_maps");
    REQUIRE(maps != nullptr);
    CHECK(maps->message == "1 material misses a map a game material needs: Wool (roughness).");

    // A picture the export did not measure counts as a real one.
    f.report.budget.textures.erase(f.report.budget.textures.end() - 3);
    const QualityScore second = f.score("full");
    const ScoreFinding* unmeasured = findingOf(second, "missing_pbr_maps");
    REQUIRE(unmeasured != nullptr);
    CHECK(has(unmeasured->message, "Fabric (normal, roughness)"));
}

TEST_CASE("an export that only checked says what it could not measure", "[core][aaacheck]")
{
    Fixture f;
    f.report.exported = false;
    f.report.checkedOnly = true;
    f.report.lightmapMeshes = 0;
    const QualityScore score = f.score("mobile");
    const ScoreFinding* notWritten = findingOf(score, "not_written");
    REQUIRE(notWritten != nullptr);
    CHECK(has(notWritten->message, "only ran the checks"));
    CHECK(findingOf(score, "texture_over_cap") == nullptr);
    CHECK(findingOf(score, "texture_memory") == nullptr);
    CHECK(findingOf(score, "missing_lightmap_uvs") == nullptr);
    CHECK(findingOf(score, "duplicate_textures") == nullptr);
}

TEST_CASE("the score loses points by severity, sorts errors first and writes its JSON", "[core][aaacheck]")
{
    Fixture f;
    f.separateMaps();
    f.report.budget.materials = 40;
    f.report.budget.slotCount = 2000;
    f.report.lightmapMeshes = 0;
    const QualityScore score = f.score("mobile");
    int errors = 0;
    int warnings = 0;
    for (std::size_t i = 0; i < score.findings.size(); ++i) {
        const std::string& s = score.findings[i].severity;
        errors += s == "error" ? 1 : 0;
        warnings += s == "warning" ? 1 : 0;
        if (i > 0) {
            const auto rank = [](const std::string& v) { return v == "error" ? 0 : v == "warning" ? 1 : 2; };
            CHECK(rank(score.findings[i - 1].severity) <= rank(s));
        }
    }
    CHECK(errors == 2);
    CHECK(score.score == std::max(0, 100 - errors * kScoreErrorCost - warnings * kScoreWarningCost));
    CHECK(score.findings.front().code == "material_count");
    CHECK(qualityScoreWords(score.score) == "Needs work");
    CHECK(qualityScoreWords(90) == "Ready for the target");
    CHECK(qualityScoreWords(70) == "Close to the target");

    const Json json = qualityScoreToJson(score);
    CHECK(json["score"] == score.score);
    CHECK(json["target"] == "mobile");
    REQUIRE(json["findings"].size() == score.findings.size());
    CHECK(json["findings"][0]["code"] == "material_count");
    CHECK(json["findings"][0]["severity"] == "error");
    CHECK(json["findings"][0].contains("fix"));
}

TEST_CASE("the materials file reads back as it was written", "[core][aaacheck]")
{
    Fixture f;
    f.separateMaps();
    f.materials.materials[1].settings.tiling = {2.0, 0.5};
    f.materials.materials[1].settings.emissiveColour = std::array<double, 3>{1.0, 0.5, 0.25};
    f.materials.materials[1].settings.emissiveStrength = 4.0;
    f.materials.materials[1].twoSided = true;
    f.materials.materials[1].blend = MaterialBlend::Masked;
    f.materials.materials[1].baseColour = {0.5, 0.25, 0.125};
    const Json json = exportMaterialsToJson(f.materials, "Flat");
    Status status;
    const ExportMaterialSet back = exportMaterialSetFromJson(json, status);
    requireOk(status);
    CHECK(back == f.materials);

    Json bad = json;
    bad["materials"][0]["textures"]["normal"] = 3;
    exportMaterialSetFromJson(bad, status);
    CHECK(status.code == ErrorCode::BadFile);
    CHECK(status.where == "/materials/0/textures/normal");
    exportMaterialSetFromJson(Json::array(), status);
    CHECK(status.code == ErrorCode::BadFile);
}

TEST_CASE("scoreLastExport reads the last export, takes the project's target and says to export first", "[core][aaacheck]")
{
    TempDir temp("aaacheck");
    const fs::path project = temp.path();
    ProjectSettings settings;

    const LastExportScore none = scoreLastExport(project, settings);
    CHECK(none.status.code == ErrorCode::NotFound);
    CHECK(none.status.message == "There is no export yet. Export the project first.");

    const LastExportScore unknown = scoreLastExport(project, settings, "ultra");
    CHECK(unknown.status.code == ErrorCode::InvalidValue);
    CHECK(has(unknown.status.message, "mobile"));

    Fixture f;
    f.separateMaps();
    const fs::path folder = exportFolder(project);
    f.report.materialsFile = folder / "Flat_materials.json";
    f.report.reportFile = folder / "export_report.json";
    f.report.startedAt = sessionNow();
    writeFile(f.report.reportFile, exportReportToJson(f.report).dump(2));
    const ExportReportRead read = readExportReport(project);
    requireOk(read.status);

    // Without the materials file the maps are not checked and the score says so.
    const LastExportScore unread = scoreLastExport(project, settings);
    requireOk(unread.status);
    CHECK(unread.score.target == "full");
    CHECK(unread.targetName == "Full quality");
    CHECK(unread.exportTarget == "full");
    CHECK(unread.exported);
    CHECK(findingOf(unread.score, "pack_orm") == nullptr);
    REQUIRE(findingOf(unread.score, "materials_unread") != nullptr);
    CHECK(unread.score.findings.back().code == "materials_unread");

    writeFile(f.report.materialsFile, exportMaterialsToJson(f.materials, "Flat").dump(2));
    settings.qualityTarget = "console";
    const LastExportScore console = scoreLastExport(project, settings);
    requireOk(console.status);
    CHECK(console.score.target == "console");
    CHECK(console.targetName == "Console");
    CHECK(console.score == scoreExport(read.report, f.materials, target("console")));
    REQUIRE(findingOf(console.score, "pack_orm") != nullptr);
    CHECK(findingOf(console.score, "materials_unread") == nullptr);

    const LastExportScore asked = scoreLastExport(project, settings, "full");
    requireOk(asked.status);
    CHECK(asked.score.target == "full");
    CHECK(findingOf(asked.score, "texture_over_cap") == nullptr);
}

namespace {

// A material of plain values only, named by key.
ExportMaterial plainMaterial(const std::string& key, double grey, double roughness, double metallic)
{
    ExportMaterial m;
    m.key = key;
    m.name = key;
    m.material = key;
    m.baseColour = {grey, grey, grey};
    m.roughness = roughness;
    m.metallic = metallic;
    return m;
}

}

TEST_CASE("a material of ordinary plain values raises no value finding", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("Plaster", 0.5, 0.6, 0.0));
    f.materials.materials.push_back(plainMaterial("Steel", 0.8, 0.3, 1.0));
    const QualityScore score = f.score("full");
    CHECK(findingOf(score, "material_albedo") == nullptr);
    CHECK(findingOf(score, "material_metallic") == nullptr);
    CHECK(findingOf(score, "material_roughness") == nullptr);
}

TEST_CASE("a base colour too dark or too bright for a non-metal is a warning", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("Soot", 0.0, 0.6, 0.0));
    f.materials.materials.push_back(plainMaterial("Snow", 1.0, 0.6, 0.0));
    const QualityScore score = f.score("full");
    const ScoreFinding* albedo = findingOf(score, "material_albedo");
    REQUIRE(albedo != nullptr);
    CHECK(albedo->severity == "warning");
    CHECK(has(albedo->message, "2 materials have a base colour no real surface has"));
    CHECK(has(albedo->message, "Soot (0)"));
    CHECK(has(albedo->message, "Snow (255)"));
    CHECK(has(albedo->message, "the average of a texture was not"));
    CHECK(has(albedo->fix, "between 30 and 240"));
}

TEST_CASE("a metal needs a bright base colour", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("DarkMetal", 0.1, 0.4, 1.0));
    f.materials.materials.push_back(plainMaterial("Aluminium", 0.9, 0.4, 1.0));
    const QualityScore score = f.score("full");
    const ScoreFinding* albedo = findingOf(score, "material_albedo");
    REQUIRE(albedo != nullptr);
    CHECK(has(albedo->message, "1 material has"));
    CHECK(has(albedo->message, "DarkMetal"));
    CHECK_FALSE(has(albedo->message, "Aluminium"));
    CHECK(has(albedo->fix, "at least 180 for a metal"));
}

TEST_CASE("a metallic value between metal and non-metal is named", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("HalfMetal", 0.5, 0.5, 0.5));
    f.materials.materials.push_back(plainMaterial("Almost", 0.5, 0.5, 0.95));
    f.materials.materials.push_back(plainMaterial("Zero", 0.5, 0.5, 0.05));
    const QualityScore score = f.score("full");
    const ScoreFinding* metallic = findingOf(score, "material_metallic");
    REQUIRE(metallic != nullptr);
    CHECK(metallic->severity == "warning");
    CHECK(metallic->message == "1 material has a metallic value between metal and non-metal: HalfMetal (0.5).");
    CHECK(has(metallic->fix, "0 for a non-metal or to 1 for a metal"));
}

TEST_CASE("a roughness of zero is a warning and a small one is not", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("Mirror", 0.5, 0.0, 0.0));
    f.materials.materials.push_back(plainMaterial("Polished", 0.5, 0.05, 0.0));
    const QualityScore score = f.score("full");
    const ScoreFinding* rough = findingOf(score, "material_roughness");
    REQUIRE(rough != nullptr);
    CHECK(rough->severity == "warning");
    CHECK(rough->message == "1 material has a roughness of 0, a perfect mirror: Mirror.");
}

TEST_CASE("values under a texture, glass and glowing materials are not checked", "[core][aaacheck]")
{
    Fixture f;
    ExportMaterial textured = plainMaterial("Textured", 0.0, 0.0, 0.5);
    textured.textures[0] = "Textures/T_Textured_BaseColor.png";
    textured.textures[2] = "Textures/T_Textured_Roughness.png";
    textured.textures[3] = "Textures/T_Textured_Metallic.png";
    ExportMaterial packed = plainMaterial("Packed", 0.5, 0.0, 0.5);
    packed.ormTexture = "Textures/T_Packed_ORM.png";
    ExportMaterial glass = plainMaterial("Glass", 0.0, 0.0, 0.0);
    glass.materialClass = MaterialClass::Glass;
    ExportMaterial strip = plainMaterial("Strip", 1.0, 0.0, 0.0);
    strip.settings.emissiveColour = std::array<double, 3>{1.0, 1.0, 1.0};
    f.materials.materials.insert(f.materials.materials.end(), {textured, packed, glass, strip});
    const QualityScore score = f.score("full");
    CHECK(findingOf(score, "material_albedo") == nullptr);
    CHECK(findingOf(score, "material_metallic") == nullptr);
    CHECK(findingOf(score, "material_roughness") == nullptr);
}

TEST_CASE("the value findings cost a warning each and are the same for every target", "[core][aaacheck]")
{
    Fixture f;
    f.materials.materials.push_back(plainMaterial("Bright", 1.0, 0.6, 0.0));
    f.materials.materials.push_back(plainMaterial("Odd", 0.5, 0.0, 0.5));
    const QualityScore full = f.score("full");
    CHECK(full.score == 100 - 3 * kScoreWarningCost);
    CHECK(findingOf(f.score("mobile"), "material_roughness") != nullptr);
}
