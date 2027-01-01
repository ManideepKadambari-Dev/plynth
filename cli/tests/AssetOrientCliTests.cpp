#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/Settings.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using Catch::Approx;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// A library in temp set in the settings, and a fake Blender. Returns the fake's path.
std::filesystem::path setUp(const TempFolder& temp) {
    REQUIRE(runChecked({"library", "init", utf8(temp.path() / "Library"), "--use"}).exitCode == kExitOk);
    return installFakeBlender(temp.path() / "fb", "5.2.0");
}

// Imports a chair with the fake Blender and returns the fake's path.
std::filesystem::path importChair(const TempFolder& temp, std::vector<std::string> extra = {}) {
    const auto fake = setUp(temp);
    const auto model = temp.path() / "in" / "chair.obj";
    std::filesystem::create_directories(model.parent_path());
    std::ofstream(model, std::ios::binary) << "o thing\n";
    std::vector<std::string> args = {"assets", "import", utf8(model), "--blender", utf8(fake)};
    args.insert(args.end(), extra.begin(), extra.end());
    REQUIRE(runChecked(args).exitCode == kExitOk);
    return fake;
}

}

TEST_CASE("assets import takes turns and bake options", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-import");
    importChair(temp, {"--rotate-x", "90", "--rotate-y", "180", "--bake-size", "512", "--no-surface-bake"});
    const auto info = runChecked({"assets", "info", "chair"});
    REQUIRE(info.exitCode == kExitOk);
    CHECK(info.answer.at("result").at("size").at("depth") == Approx(0.9));
    std::ifstream blend(temp.path() / "Library" / "assets" / "items" / "chair" / "asset.blend", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(blend)), std::istreambuf_iterator<char>());
    CHECK(text.find("turn=90,180,0") != std::string::npos);
}

TEST_CASE("assets import takes the normal map convention", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-import-normal");
    const auto fake = importChair(temp, {"--normal", "directx"});
    std::ifstream log(fake.parent_path() / "fake_jobs.log", std::ios::binary);
    nlohmann::json params;
    for (std::string line; std::getline(log, line);) {
        if (line.empty()) continue;
        const auto job = nlohmann::json::parse(line);
        if (job.at("task") == "cleanup_asset") params = job.at("params");
    }
    CHECK(params.at("normal") == "directx");
}

TEST_CASE("assets import refuses bad turns and bake sizes", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-import-bad");
    const auto fake = setUp(temp);
    const auto model = temp.path() / "in" / "chair.obj";
    std::filesystem::create_directories(model.parent_path());
    std::ofstream(model, std::ios::binary) << "o thing\n";
    const auto run = [&](std::vector<std::string> extra) {
        std::vector<std::string> args = {"assets", "import", utf8(model), "--blender", utf8(fake)};
        args.insert(args.end(), extra.begin(), extra.end());
        return runChecked(args);
    };
    CHECK(errorCode(run({"--rotate-x", "45"})) == "invalid_value");
    CHECK(errorCode(run({"--rotate-y", "360"})) == "invalid_value");
    CHECK(errorCode(run({"--bake-size", "100"})) == "invalid_value");
    CHECK(errorCode(run({"--bake-size", "300"})) == "invalid_value");
    CHECK(errorCode(run({"--bake-size", "16384"})) == "invalid_value");
    CHECK(errorCode(run({"--normal", "sideways"})) == "invalid_value");
    CHECK(runChecked({"assets", "search"}).answer.at("result").at("count") == 0);
}

TEST_CASE("assets info lists the parts", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-parts");
    importChair(temp);
    const auto info = runChecked({"assets", "info", "chair"});
    REQUIRE(info.exitCode == kExitOk);
    const auto& parts = info.answer.at("result").at("parts");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].at("name") == "fake_part");
    CHECK(parts[0].at("materials") == nlohmann::json::array({"Fake"}));
    CHECK(parts[0].at("triangles") == 12);
}

TEST_CASE("assets orient turns the asset and measures it again", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-asset");
    const auto fake = importChair(temp);
    const auto outcome = runChecked({"assets", "orient", "chair", "--x", "90", "--blender", utf8(fake)});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("asset").at("id") == "chair");
    CHECK(result.at("turns").at("x") == 90);
    CHECK(result.at("turns").at("z") == 0);
    CHECK(result.at("items_updated") == 0);
    CHECK(result.at("asset").at("size").at("depth") == Approx(0.9));
    CHECK(result.at("asset").at("size").at("height") == Approx(0.5));
}

TEST_CASE("assets orient refuses bad requests", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-bad");
    const auto fake = importChair(temp);
    const auto blender = utf8(fake);
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--x", "45", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--blender", blender})) == "bad_arguments");
    CHECK(errorCode(runChecked({"assets", "orient", "nothing", "--x", "90", "--blender", blender})) == "not_found");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--x", "90", "--blender",
                                utf8(temp.path() / "none" / "blender.exe")})) == "blender_not_found");
}

TEST_CASE("assets orient --update-items gives placed items the new size", "[cli][orient]") {
    SettingsReset reset;
    const Sample sample("orient-items");
    const auto fake = importChair(sample.temp);
    const auto placed = sample.run({"place", "chair", "--x", "3", "--y", "3"});
    REQUIRE(placed.exitCode == kExitOk);
    CHECK(placed.answer.at("result").at("item").at("size").at("depth") == Approx(0.5));

    const auto without = sample.run({"assets", "orient", "chair", "--x", "90", "--blender", utf8(fake)});
    REQUIRE(without.exitCode == kExitOk);
    CHECK(without.answer.at("result").at("items_updated") == 0);
    CHECK(sample.run({"item", "show", "i1"}).answer.at("result").at("item").at("size").at("depth") == Approx(0.5));

    const auto updated =
        sample.run({"assets", "orient", "chair", "--y", "90", "--update-items", "--blender", utf8(fake)});
    REQUIRE(updated.exitCode == kExitOk);
    CHECK(updated.answer.at("result").at("items_updated") == 1);
    const auto shown = sample.run({"item", "show", "i1"});
    CHECK(shown.answer.at("result").at("item").at("size").at("depth") == Approx(0.9));
    CHECK(shown.answer.at("result").at("item").at("size").at("height") == Approx(0.5));

    const auto again =
        sample.run({"assets", "orient", "chair", "--x", "90", "--update-items", "--blender", utf8(fake)});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("items_updated") == 0);
}

TEST_CASE("assets orient takes the front and top sides", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-sides");
    const auto fake = importChair(temp);
    const auto blender = utf8(fake);
    const auto turned = runChecked({"assets", "orient", "chair", "--front", "left", "--top", "top", "--blender", blender});
    REQUIRE(turned.exitCode == kExitOk);
    const auto& result = turned.answer.at("result");
    CHECK(result.at("turned") == true);
    CHECK(result.at("turns").at("x") == 0);
    CHECK(result.at("turns").at("y") == 0);
    CHECK(result.at("turns").at("z") == 90);

    const auto same = runChecked({"assets", "orient", "chair", "--front", "front", "--top", "top", "--blender", blender});
    REQUIRE(same.exitCode == kExitOk);
    CHECK(same.answer.at("result").at("turned") == false);
}

TEST_CASE("assets orient refuses bad sides", "[cli][orient]") {
    SettingsReset reset;
    TempFolder temp("orient-sides-bad");
    const auto fake = importChair(temp);
    const auto blender = utf8(fake);
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--front", "left", "--blender", blender})) == "bad_arguments");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--front", "left", "--top", "right", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--front", "left", "--top", "left", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--front", "side", "--top", "top", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "orient", "chair", "--front", "left", "--top", "top", "--x", "90", "--blender", blender})) == "bad_arguments");
}
