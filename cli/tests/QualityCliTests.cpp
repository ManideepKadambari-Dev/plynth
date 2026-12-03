#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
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
