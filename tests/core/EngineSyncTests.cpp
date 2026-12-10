#include "TestSupport.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/EngineSync.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A 40 digit hash made of one repeated digit.
std::string hashOf(char digit)
{
    return std::string(40, digit);
}

// A mesh result with a name and a hash; the fields in between keep their defaults.
ExportMeshOutput meshOut(const std::string& name, int slots, long long triangles, const std::string& hash)
{
    ExportMeshOutput mesh;
    mesh.name = name;
    mesh.slotCount = slots;
    mesh.triangles = triangles;
    mesh.hash = hash;
    return mesh;
}

// A materials file with the two entries the tests change.
void writeMaterials(const fs::path& file, double red)
{
    nlohmann::json json = {{"format", "plynth-export-materials"},
                           {"materials", nlohmann::json::array({{{"key", "brick"}, {"values", {{"base_color", {red, 0.2, 0.1}}}}},
                                                                 {{"key", "plaster"}, {"values", {{"base_color", {0.9, 0.9, 0.9}}}}}})}};
    std::ofstream(file, std::ios::binary) << json.dump(2);
}

// An export report with a shell mesh for each of two floors, a parts mesh, a furniture mesh, the materials file and
// one texture, all with hashes.
ExportReport makeReport(const fs::path& folder)
{
    ExportReport report;
    report.materialsFile = folder / "Flat_materials.json";
    writeMaterials(report.materialsFile, 0.7);
    ExportFileOutput walls;
    walls.group = "structure";
    walls.file = "Flat_Walls.fbx";
    walls.meshes = {meshOut("SM_Flat_Walls_f1", 2, 100, hashOf('1')), meshOut("SM_Flat_Walls_f2", 2, 100, hashOf('2'))};
    ExportFileOutput parts;
    parts.group = "structure";
    parts.file = "Flat_Parts.fbx";
    parts.role = "parts";
    parts.meshes = {meshOut("SM_Flat_Door_ab12cd", 1, 10, hashOf('3'))};
    ExportFileOutput furniture;
    furniture.group = "furniture_r1";
    furniture.file = "Flat_Furniture.fbx";
    furniture.meshes = {meshOut("SM_Flat_Furniture", 1, 10, hashOf('4'))};
    report.fileOutputs = {walls, parts, furniture};
    ExportTextureOutput texture;
    texture.file = "T_brick_C.png";
    texture.hash = hashOf('5');
    report.budget.textures = {texture};
    return report;
}

// Finds one fingerprint by kind and name.
EngineFingerprint* find(std::vector<EngineFingerprint>& list, const std::string& kind, const std::string& name)
{
    for (EngineFingerprint& item : list) {
        if (item.kind == kind && item.name == name) return &item;
    }
    return nullptr;
}

// What a good send of everything leaves in the record.
std::map<std::string, std::string> recordAfterFullSend(const std::vector<EngineFingerprint>& now)
{
    return nextSentRecord(now, {}, EngineSendSet{});
}

}

TEST_CASE("an export lists a fingerprint for every mesh, material and texture", "[core][link][sync]")
{
    TempDir tmp("sync-prints");
    const std::vector<EngineFingerprint> list = exportFingerprints(makeReport(tmp.path()));
    CHECK(list.size() == 4 + 2 + 1);
    std::vector<EngineFingerprint> copy = list;
    REQUIRE(find(copy, "mesh", "SM_Flat_Walls_f1"));
    CHECK(find(copy, "mesh", "SM_Flat_Walls_f1")->hash == hashOf('1'));
    CHECK(find(copy, "mesh", "SM_Flat_Walls_f1")->needs == EngineSendSet{true, false, false});
    CHECK(find(copy, "mesh", "SM_Flat_Door_ab12cd")->needs == EngineSendSet{false, true, true});
    CHECK(find(copy, "mesh", "SM_Flat_Furniture")->needs == EngineSendSet{false, false, true});
    REQUIRE(find(copy, "material", "brick"));
    CHECK_FALSE(find(copy, "material", "brick")->hash.empty());
    REQUIRE(find(copy, "texture", "T_brick_C.png"));
    CHECK(find(copy, "texture", "T_brick_C.png")->hash == hashOf('5'));
    CHECK(fingerprintKey("mesh", "SM_A") == "mesh/SM_A");
}

TEST_CASE("a texture without a hash from the worker is hashed from its file", "[core][link][sync]")
{
    TempDir tmp("sync-texture-file");
    ExportReport report = makeReport(tmp.path());
    report.texturesFolder = tmp.path() / "Textures";
    fs::create_directories(report.texturesFolder);
    report.budget.textures[0].hash.clear();
    std::ofstream(report.texturesFolder / "T_brick_C.png", std::ios::binary) << "one";
    const std::string first = exportFingerprints(report).back().hash;
    CHECK_FALSE(first.empty());
    std::ofstream(report.texturesFolder / "T_brick_C.png", std::ios::binary) << "two";
    CHECK(exportFingerprints(report).back().hash != first);
    fs::remove(report.texturesFolder / "T_brick_C.png");
    CHECK(exportFingerprints(report).back().hash.empty());
}

TEST_CASE("when nothing changed since the last send nothing is changed", "[core][link][sync]")
{
    TempDir tmp("sync-same");
    const std::vector<EngineFingerprint> now = exportFingerprints(makeReport(tmp.path()));
    const EngineChanges changes = detectChanges(now, recordAfterFullSend(now), true);
    CHECK_FALSE(changes.everything);
    CHECK(changes.changedCount(changes.meshes) == 0);
    CHECK(changes.unchangedCount(changes.meshes) == 4);
    CHECK(changes.changedCount(changes.materials) == 0);
    CHECK(changes.changedCount(changes.textures) == 0);
    CHECK(changes.unchangedCount(changes.textures) == 1);
}

TEST_CASE("a moved wall changes only the meshes of its floor", "[core][link][sync]")
{
    TempDir tmp("sync-wall");
    ExportReport report = makeReport(tmp.path());
    const std::map<std::string, std::string> sent = recordAfterFullSend(exportFingerprints(report));
    report.fileOutputs[0].meshes[0].hash = hashOf('9');
    const EngineChanges changes = detectChanges(exportFingerprints(report), sent, true);
    CHECK_FALSE(changes.everything);
    CHECK(changes.meshes.at("SM_Flat_Walls_f1"));
    CHECK_FALSE(changes.meshes.at("SM_Flat_Walls_f2"));
    CHECK_FALSE(changes.meshes.at("SM_Flat_Door_ab12cd"));
    CHECK_FALSE(changes.meshes.at("SM_Flat_Furniture"));
    CHECK(changes.changedCount(changes.meshes) == 1);
    CHECK(changes.changedCount(changes.materials) == 0);
    CHECK(changes.changedCount(changes.textures) == 0);
}

TEST_CASE("a material colour change changes only that material", "[core][link][sync]")
{
    TempDir tmp("sync-colour");
    ExportReport report = makeReport(tmp.path());
    const std::map<std::string, std::string> sent = recordAfterFullSend(exportFingerprints(report));
    writeMaterials(report.materialsFile, 0.1);
    const EngineChanges changes = detectChanges(exportFingerprints(report), sent, true);
    CHECK(changes.materials.at("brick"));
    CHECK_FALSE(changes.materials.at("plaster"));
    CHECK(changes.changedCount(changes.meshes) == 0);
    CHECK(changes.changedCount(changes.textures) == 0);
}

TEST_CASE("anything unsure counts as changed", "[core][link][sync]")
{
    TempDir tmp("sync-unsure");
    ExportReport report = makeReport(tmp.path());
    std::vector<EngineFingerprint> now = exportFingerprints(report);
    const std::map<std::string, std::string> sent = recordAfterFullSend(now);

    const EngineChanges none = detectChanges(now, {}, true);
    CHECK(none.everything);
    CHECK(none.unchangedCount(none.meshes) == 0);
    CHECK(none.changedCount(none.textures) == 1);

    const EngineChanges again = detectChanges(now, sent, false);
    CHECK(again.everything);
    CHECK(again.changedCount(again.meshes) == 4);

    find(now, "mesh", "SM_Flat_Walls_f2")->hash.clear();
    const EngineChanges noHash = detectChanges(now, sent, true);
    CHECK(noHash.meshes.at("SM_Flat_Walls_f2"));
    CHECK(noHash.changedCount(noHash.meshes) == 1);

    now = exportFingerprints(report);
    now.push_back({"mesh", "SM_Flat_New", hashOf('7'), EngineSendSet{}});
    CHECK(detectChanges(now, sent, true).meshes.at("SM_Flat_New"));
}

TEST_CASE("the changes make the job section and set the flags of an assembly", "[core][link][sync]")
{
    TempDir tmp("sync-json");
    ExportReport report = makeReport(tmp.path());
    const std::map<std::string, std::string> sent = recordAfterFullSend(exportFingerprints(report));
    report.fileOutputs[0].meshes[1].hash = hashOf('8');
    const EngineChanges changes = detectChanges(exportFingerprints(report), sent, true);
    const Json json = changesToJson(changes);
    CHECK(json["everything"] == false);
    CHECK(json["meshes"]["SM_Flat_Walls_f2"] == true);
    CHECK(json["meshes"]["SM_Flat_Walls_f1"] == false);
    CHECK(json["materials"]["brick"] == false);
    CHECK(json["textures"]["T_brick_C.png"] == false);

    ExportAssembly assembly;
    assembly.meshes.resize(3);
    assembly.meshes[0].asset = "SM_Flat_Walls_f1";
    assembly.meshes[1].asset = "SM_Flat_Walls_f2";
    assembly.meshes[2].asset = "SM_Not_Listed";
    assembly.materials.push_back({"brick", hashOf('1'), true});
    assembly.textures.push_back({"Textures/T_brick_C.png", hashOf('5'), true});
    applyChangesToAssembly(assembly, changes);
    CHECK_FALSE(assembly.meshes[0].changed);
    CHECK(assembly.meshes[1].changed);
    CHECK(assembly.meshes[2].changed);
    CHECK_FALSE(assembly.materials[0].changed);
    CHECK_FALSE(assembly.textures[0].changed);
}

TEST_CASE("the next record keeps what a partial send did not deliver", "[core][link][sync]")
{
    TempDir tmp("sync-next");
    ExportReport report = makeReport(tmp.path());
    const std::vector<EngineFingerprint> first = exportFingerprints(report);
    const std::map<std::string, std::string> full = recordAfterFullSend(first);
    CHECK(full.size() == first.size());

    // The shell and the furniture change, then only the shell is sent.
    report.fileOutputs[0].meshes[0].hash = hashOf('a');
    report.fileOutputs[2].meshes[0].hash = hashOf('b');
    const std::vector<EngineFingerprint> second = exportFingerprints(report);
    const std::map<std::string, std::string> next = nextSentRecord(second, full, EngineSendSet{true, false, false});
    CHECK(next.at("mesh/SM_Flat_Walls_f1") == hashOf('a'));
    CHECK(next.at("mesh/SM_Flat_Furniture") == hashOf('4'));
    CHECK(next.at("mesh/SM_Flat_Door_ab12cd") == hashOf('3'));
    // Materials and textures are shared, so a run that skipped a part does not record them as new.
    CHECK(next.size() == full.size());

    // A mesh that is no longer exported leaves the record, and one never sent stays out of it.
    report.fileOutputs[1].meshes.clear();
    ExportFileOutput extra;
    extra.group = "furniture_r2";
    extra.meshes = {meshOut("SM_Flat_Chair", 1, 10, hashOf('c'))};
    report.fileOutputs.push_back(extra);
    const std::map<std::string, std::string> third = nextSentRecord(exportFingerprints(report), next, EngineSendSet{true, true, false});
    CHECK(third.count("mesh/SM_Flat_Door_ab12cd") == 0);
    CHECK(third.count("mesh/SM_Flat_Chair") == 0);
    CHECK(third.at("mesh/SM_Flat_Furniture") == hashOf('4'));
}

TEST_CASE("the sent record is written for its target and read back", "[core][link][sync]")
{
    TempDir tmp("sync-write");
    const fs::path root = tmp.path() / "Game";
    const std::map<std::string, std::string> record{{"mesh/SM_A", hashOf('1')}, {"texture/T_A.png", hashOf('2')}};
    requireOk(writeSentRecord(tmp.path(), kUnrealLinkId, root, record));
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root) == record);
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, tmp.path() / "Other").empty());
}
