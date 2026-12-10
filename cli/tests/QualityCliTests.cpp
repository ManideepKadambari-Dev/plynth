#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/ExportMaterials.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Clears the settings file when a test starts and when it ends.
struct QualitySettingsReset {
    QualitySettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~QualitySettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// A texture entry of the budget in export_report.json, at its own size.
nlohmann::json budgetTexture(const std::string& file, int size, long long bytes) {
    return {{"file", file}, {"width", size}, {"height", size}, {"source_width", size}, {"source_height", size},
            {"bytes", bytes}, {"packed", nlohmann::json::array()}};
}

// The saved project.json of a sample.
nlohmann::json savedProject(const Sample& sample) {
    return nlohmann::json::parse(readFile(sample.folder / "project.json"));
}

}

TEST_CASE("quality targets lists every target, full first and the default", "[cli][quality]") {
    const auto listed = plynth::cli::testing::runChecked({"quality", "targets"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("command") == "quality targets");
    const auto& result = listed.answer.at("result");
    CHECK(result.at("default") == "full");
    const auto& targets = result.at("targets");
    REQUIRE(targets.size() >= 4);
    CHECK(targets[0].at("id") == "full");
    CHECK(targets[0].at("texture_size").is_null());
    CHECK(targets[0].at("pack_orm") == false);
    CHECK(targets[3].at("id") == "mobile");
    CHECK(targets[3].at("texture_size") == 1024);
    CHECK(targets[3].at("small_item_texture_size") == 512);
    CHECK(targets[3].at("nanite") == false);
    CHECK(targets[3].at("pack_orm") == true);

    const auto json = plynth::cli::testing::runChecked({"quality", "targets", "--json"});
    REQUIRE(json.exitCode == kExitOk);
    CHECK(json.answer.at("result") == result);
}

TEST_CASE("project set --quality-target writes the target and its budget, and full puts full size back", "[cli][quality][budget]") {
    QualitySettingsReset reset;
    Sample sample("quality-set");
    sample.drawRoomSquare();
    const std::string plan = readFile(sample.folder / "plan.json");
    CHECK_FALSE(savedProject(sample).contains("quality_target"));
    CHECK_FALSE(sample.run({"project", "info"}).answer.at("result").contains("quality_target"));

    const auto mobile = sample.run({"project", "set", "--quality-target", "mobile"});
    REQUIRE(mobile.exitCode == kExitOk);
    CHECK(mobile.answer.at("result").at("quality_target") == "mobile");
    CHECK(mobile.answer.at("result").at("budget").at("texture_size") == 1024);
    CHECK(savedProject(sample).at("quality_target") == "mobile");
    CHECK(savedProject(sample).at("budget").at("texture_size") == 1024);
    CHECK(savedProject(sample).at("budget").at("small_item_texture_size") == 512);
    CHECK(sample.run({"project", "info"}).answer.at("result").at("quality_target") == "mobile");
    CHECK(readFile(sample.folder / "plan.json") == plan);

    const auto full = sample.run({"project", "set", "--quality-target", "full"});
    REQUIRE(full.exitCode == kExitOk);
    CHECK(full.answer.at("result").at("quality_target") == "full");
    CHECK_FALSE(savedProject(sample).contains("quality_target"));
    CHECK(savedProject(sample).at("budget").at("texture_size").is_null());
    CHECK(sample.run({"export", "budget"}).answer.at("result").at("is_default") == true);
}

TEST_CASE("project set refuses an unknown quality target and changes nothing", "[cli][quality]") {
    QualitySettingsReset reset;
    Sample sample("quality-refuse");
    sample.drawRoomSquare();
    const std::string project = readFile(sample.folder / "project.json");
    const auto refused = sample.run({"project", "set", "--quality-target", "ultra", "--grid", "0.25"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "invalid_value");
    CHECK(refused.answer.at("error").at("message").get<std::string>().find("mobile") != std::string::npos);
    CHECK(readFile(sample.folder / "project.json") == project);
}

TEST_CASE("export removes hidden faces unless --keep-hidden-faces is given", "[cli][export][hidden]") {
    QualitySettingsReset reset;
    Sample sample("hidden-faces");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    const fs::path reportFile = sample.folder / "export" / "export_report.json";

    REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);
    auto budget = nlohmann::json::parse(readFile(reportFile)).at("budget");
    CHECK(budget.at("hidden_faces_removed") == 5);
    CHECK(budget.at("hidden_triangles_removed") == 8);

    REQUIRE(sample.run({"export", "--keep-hidden-faces", "--blender", utf8(fake)}).exitCode == kExitOk);
    budget = nlohmann::json::parse(readFile(reportFile)).at("budget");
    CHECK(budget.at("hidden_faces_removed") == 0);
    CHECK(budget.at("hidden_triangles_removed") == 0);

    const auto stray = sample.run({"export", "report", "--keep-hidden-faces"});
    CHECK(stray.exitCode == kExitBadArguments);
    CHECK(errorCode(stray) == "bad_arguments");
}

TEST_CASE("export writes the outside only version and tells the faces apart only when asked", "[cli][export][zones]") {
    QualitySettingsReset reset;
    Sample sample("zones");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    const fs::path reportFile = sample.folder / "export" / "export_report.json";

    REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);
    auto report = nlohmann::json::parse(readFile(reportFile));
    CHECK_FALSE(report.contains("exterior"));
    CHECK_FALSE(report.contains("interior_split"));

    const auto asked = sample.run({"export", "--split-interior", "--exterior-only", "--blender", utf8(fake)});
    REQUIRE(asked.exitCode == kExitOk);
    report = nlohmann::json::parse(readFile(reportFile));
    CHECK(report.at("exterior").at("back_planes") == 3);
    CHECK(report.at("exterior").at("triangles") == 90);
    CHECK(report.at("interior_split").at("split_objects") == 2);
    CHECK(report.at("interior_split").at("inside_openings") == nlohmann::json::array({"o2"}));
    const fs::path exteriorFile = plynth::pathFromUtf8(report.at("exterior").at("file").get<std::string>());
    CHECK(exteriorFile.filename().string().find("_Exterior.fbx") != std::string::npos);
    CHECK(fs::is_regular_file(exteriorFile));

    const auto again = sample.run({"export", "--blender", utf8(fake)});
    REQUIRE(again.exitCode == kExitOk);
    CHECK_FALSE(nlohmann::json::parse(readFile(reportFile)).contains("exterior"));
    CHECK_FALSE(fs::exists(exteriorFile));

    const auto stray = sample.run({"export", "report", "--exterior-only"});
    CHECK(stray.exitCode == kExitBadArguments);
    CHECK(errorCode(stray) == "bad_arguments");
    const auto strayZones = sample.run({"export", "report", "--split-interior"});
    CHECK(strayZones.exitCode == kExitBadArguments);
}

TEST_CASE("export --pack-orm belongs to the export itself", "[cli][quality][orm]") {
    QualitySettingsReset reset;
    Sample sample("quality-pack");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    const auto packed = sample.run({"export", "--pack-orm", "--blender", utf8(fake)});
    CHECK(packed.exitCode == kExitOk);

    const auto stray = sample.run({"export", "report", "--pack-orm"});
    CHECK(stray.exitCode == kExitBadArguments);
    CHECK(errorCode(stray) == "bad_arguments");
}

TEST_CASE("export --atlas, --trim-sheets and --bake-wear reach the worker and show in the budget", "[cli][quality][sheets]") {
    QualitySettingsReset reset;
    Sample sample("quality-sheets");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);

    const auto plain = sample.run({"export", "--blender", utf8(fake)});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").at("budget").contains("sheets"));

    const auto all = sample.run({"export", "--atlas", "--trim-sheets", "--bake-wear", "--no-reuse", "--blender", utf8(fake)});
    REQUIRE(all.exitCode == kExitOk);
    const auto& sheets = all.answer.at("result").at("budget").at("sheets");
    CHECK(sheets.contains("atlas"));
    CHECK(sheets.contains("trim_sheet"));
    CHECK(sheets.at("bake_wear").at("layer") == "Plynth_Shape");

    const auto one = sample.run({"export", "--bake-wear", "--no-reuse", "--blender", utf8(fake)});
    REQUIRE(one.exitCode == kExitOk);
    const auto& only = one.answer.at("result").at("budget").at("sheets");
    CHECK(only.contains("bake_wear"));
    CHECK_FALSE(only.contains("atlas"));

    for (const char* flag : {"--atlas", "--trim-sheets", "--bake-wear"}) {
        const auto stray = sample.run({"export", "report", flag});
        CHECK(stray.exitCode == kExitBadArguments);
        CHECK(errorCode(stray) == "bad_arguments");
    }
}

TEST_CASE("check says to export first and refuses an unknown target", "[cli][aaacheck]") {
    QualitySettingsReset reset;
    Sample sample("aaacheck-none");
    sample.drawRoomSquare();
    const auto none = sample.run({"check"});
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");
    CHECK(none.answer.at("error").at("message").get<std::string>().find("Export the project first") != std::string::npos);

    const auto unknown = sample.run({"check", "--target", "ultra"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "invalid_value");
    CHECK(unknown.answer.at("error").at("message").get<std::string>().find("mobile") != std::string::npos);
}

TEST_CASE("check scores the last export against the project's target or the one asked", "[cli][aaacheck]") {
    QualitySettingsReset reset;
    Sample sample("aaacheck-score");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);

    // An 8K and a 4K picture in the last export, as a full size export of large maps writes them.
    const fs::path file = sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report["budget"]["textures"] = nlohmann::json::array(
        {budgetTexture("T_Brick_BaseColor.png", 8192, 1001), budgetTexture("T_Oak_BaseColor.png", 4096, 1002)});
    report["budget"]["drawn_triangles"] = 1200000;
    std::ofstream(file, std::ios::binary | std::ios::trunc) << report.dump(2);
    const std::string project = readFile(sample.folder / "project.json");

    const auto full = sample.run({"check"});
    REQUIRE(full.exitCode == kExitOk);
    CHECK(full.answer.at("command") == "check");
    const auto& result = full.answer.at("result");
    CHECK(result.at("target") == "full");
    CHECK(result.at("target_name") == "Full quality");
    CHECK(result.at("project_target") == "full");
    CHECK(result.at("export_target") == "full");
    CHECK(result.at("exported") == true);
    CHECK(result.at("score").is_number_integer());
    CHECK(result.at("summary").is_string());
    REQUIRE(result.at("findings").is_array());
    bool memory = false;
    for (const auto& finding : result.at("findings")) {
        CHECK(finding.at("code") != "texture_over_cap");
        memory = memory || finding.at("code") == "texture_memory";
        CHECK(finding.contains("severity"));
        CHECK(finding.contains("message"));
        CHECK(finding.contains("fix"));
    }
    CHECK(memory);

    const auto mobile = sample.run({"check", "--target", "mobile", "--json"});
    REQUIRE(mobile.exitCode == kExitOk);
    CHECK(mobile.answer.at("result").at("target") == "mobile");
    bool overCap = false;
    for (const auto& finding : mobile.answer.at("result").at("findings")) {
        overCap = overCap || finding.at("code") == "texture_over_cap";
    }
    CHECK(overCap);
    CHECK(mobile.answer.at("result").at("score").get<int>() < result.at("score").get<int>());
    CHECK(readFile(sample.folder / "project.json") == project);

    REQUIRE(sample.run({"project", "set", "--quality-target", "console"}).exitCode == kExitOk);
    const auto alone = sample.run({"check", "--target"});
    REQUIRE(alone.exitCode == kExitOk);
    CHECK(alone.answer.at("result").at("target") == "console");
    CHECK(alone.answer.at("result").at("project_target") == "console");
}

TEST_CASE("check warns about material values no real material has", "[cli][aaacheck][materialvalues]") {
    QualitySettingsReset reset;
    Sample sample("aaacheck-values");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);

    // A materials file with one material of plain values: a mirror that is half metal.
    plynth::ExportMaterial odd;
    odd.key = "OddMetal";
    odd.name = "OddMetal";
    odd.roughness = 0.0;
    odd.metallic = 0.5;
    plynth::ExportMaterialSet set;
    set.materials.push_back(odd);
    const fs::path materials = sample.folder / "export" / "values_materials.json";
    std::ofstream(materials, std::ios::binary | std::ios::trunc) << plynth::exportMaterialsToJson(set, "Test").dump(2);
    const fs::path file = sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report["materials_file"] = "values_materials.json";
    std::ofstream(file, std::ios::binary | std::ios::trunc) << report.dump(2);

    const auto checked = sample.run({"check"});
    REQUIRE(checked.exitCode == kExitOk);
    bool metallic = false;
    bool roughness = false;
    for (const auto& finding : checked.answer.at("result").at("findings")) {
        const std::string code = finding.at("code").get<std::string>();
        if (code == "material_metallic") {
            metallic = true;
            CHECK(finding.at("severity") == "warning");
            CHECK(finding.at("message").get<std::string>().find("OddMetal") != std::string::npos);
        }
        roughness = roughness || code == "material_roughness";
    }
    CHECK(metallic);
    CHECK(roughness);
}
