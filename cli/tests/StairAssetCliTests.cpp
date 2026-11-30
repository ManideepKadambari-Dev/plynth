#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::MaterialLibrary;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Writes one asset folder by hand with a size, its slots and parts, and indexes it.
void makeStairAsset(const std::filesystem::path& library, const std::string& id, plynth::AssetSize size) {
    plynth::Status status;
    auto catalog = plynth::AssetCatalog::open(plynth::libraryPaths(library), status);
    REQUIRE(status.ok());
    const auto folder = catalog->paths().assetItems / id;
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "asset.blend", std::ios::binary) << "x";
    plynth::AssetInfo info;
    info.id = id;
    info.name = id;
    info.categories = {"sofa"};
    info.source.kind = "local_file";
    info.source.reference = id + ".obj";
    info.source.importedAt = plynth::sessionNow();
    info.size = size;
    info.triangles = 160;
    info.blendBytes = 1;
    info.blenderVersion = "5.2.0";
    info.materials = {"Wood", "Metal"};
    info.parts = std::vector<plynth::AssetPart>{{"stair_01", {"Wood"}, 100}, {"rail_01", {"Metal"}, 50}};
    REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
    REQUIRE(catalog->indexAsset(info).ok());
}

// A project with a floor above, the material library and a straight stair asset 1 m wide, 4 m deep and 3.2 m high.
struct StairAssetSample {
    explicit StairAssetSample(const std::string& name) : sample(name), library(name + "-lib") {
        makeStairAsset(library.root, "oak_stair", {1.0, 4.0, 3.2});
        REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    }

    Sample sample;
    MaterialLibrary library;
};

}

TEST_CASE("stair add with an asset keeps the type, takes the asset's size and shows it in the answer",
          "[cli][stair][asset]") {
    StairAssetSample s("stair-asset-add");
    const auto added = s.sample.run({"stair", "add", "--x", "1", "--y", "1", "--asset", "oak_stair"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& asset = added.answer.at("result").at("asset");
    CHECK(added.answer.at("result").at("type") == "straight");
    CHECK(asset.at("id") == "oak_stair");
    CHECK_THAT(asset.at("size").at("depth").get<double>(), WithinAbs(4.0, 1e-9));
    CHECK_THAT(asset.at("top").get<double>(), WithinAbs(3.2, 1e-9));
    CHECK_THAT(asset.at("stretch").get<double>(), WithinAbs(0.0, 1e-9));
    CHECK(asset.at("materials").empty());
    CHECK(readFile(s.sample.folder / "plan.json").find("oak_stair") != std::string::npos);

    const auto plain = s.sample.run({"stair", "add", "--x", "4", "--y", "1"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK(plain.answer.at("result").at("asset").is_null());
}

TEST_CASE("stair set swaps a stair to an asset and back, and the top step height can be set",
          "[cli][stair][asset]") {
    StairAssetSample s("stair-asset-swap");
    REQUIRE(s.sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);

    const auto onto = s.sample.run({"stair", "set", "s1", "--asset", "oak_stair"});
    REQUIRE(onto.exitCode == kExitOk);
    CHECK(onto.answer.at("result").at("asset").at("id") == "oak_stair");

    const auto top = s.sample.run({"stair", "set", "s1", "--asset-top", "3.0"});
    REQUIRE(top.exitCode == kExitOk);
    CHECK_THAT(top.answer.at("result").at("asset").at("top").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK_THAT(top.answer.at("result").at("asset").at("stretch").get<double>(), WithinAbs(3.2 / 3.0 - 1.0, 1e-3));

    const auto back = s.sample.run({"stair", "set", "s1", "--asset", "none"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("asset").is_null());
    CHECK(back.answer.at("result").at("type") == "straight");
}

TEST_CASE("stair add and stair set refuse a ramp, an unknown asset and a bad top, and change nothing",
          "[cli][stair][asset]") {
    StairAssetSample s("stair-asset-refuse");
    REQUIRE(s.sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);
    REQUIRE(s.sample.run({"stair", "add", "--x", "4", "--y", "1", "--type", "ramp"}).exitCode == kExitOk);
    const auto before = readFile(s.sample.folder / "plan.json");

    const auto ramp = s.sample.run({"stair", "set", "s2", "--asset", "oak_stair"});
    CHECK(ramp.exitCode == kExitFailed);
    CHECK(errorCode(ramp) == "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "add", "--x", "7", "--y", "1", "--type", "ramp", "--asset", "oak_stair"})) ==
          "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "set", "s1", "--asset", "no_such_asset"})) == "not_found");
    CHECK(errorCode(s.sample.run({"stair", "set", "s1", "--asset", "oak_stair", "--asset-top", "9"})) ==
          "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "set", "s1", "--asset-top", "2"})) == "invalid_value");
    CHECK(s.sample.run({"stair", "add", "--x", "1", "--y", "1", "--asset-top", "2"}).exitCode != kExitOk);
    CHECK(s.sample.run({"stair", "set", "s1", "--asset", "none", "--asset-top", "2"}).exitCode != kExitOk);
    CHECK(readFile(s.sample.folder / "plan.json") == before);
}

TEST_CASE("stair look, material and hide set the look of an asset stair and refuse an unknown slot and part",
          "[cli][stair][asset][look]") {
    StairAssetSample s("stair-asset-look");
    REQUIRE(s.sample.run({"stair", "add", "--x", "1", "--y", "1", "--asset", "oak_stair"}).exitCode == kExitOk);

    const auto look = s.sample.run({"stair", "look", "s1"});
    REQUIRE(look.exitCode == kExitOk);
    CHECK(look.answer.at("result").at("asset") == "oak_stair");
    CHECK(look.answer.at("result").at("slots").size() == 2);
    CHECK(look.answer.at("result").at("parts").size() == 2);
    CHECK(look.answer.at("result").at("customised") == false);

    const auto set = s.sample.run({"stair", "material", "s1", "--slot", "Wood", "--material", "red_brick"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("slots").at(0).at("material") == "red_brick");
    const auto hidden = s.sample.run({"stair", "hide", "s1", "--part", "rail_01"});
    REQUIRE(hidden.exitCode == kExitOk);
    CHECK(hidden.answer.at("result").at("parts").at(1).at("hidden") == true);

    const auto listed = s.sample.run({"stair", "list"});
    const auto& asset = listed.answer.at("result").at("stairs").at(0).at("asset");
    CHECK(asset.at("materials").at(0).at("slot") == "Wood");
    CHECK(asset.at("hidden_parts").at(0) == "rail_01");

    const auto before = readFile(s.sample.folder / "plan.json");
    CHECK(errorCode(s.sample.run({"stair", "material", "s1", "--slot", "Glass", "--material", "red_brick"})) ==
          "not_found");
    CHECK(errorCode(s.sample.run({"stair", "hide", "s1", "--part", "nothing_01"})) == "not_found");
    CHECK(readFile(s.sample.folder / "plan.json") == before);

    const auto shown = s.sample.run({"stair", "hide", "s1", "--part", "rail_01", "--show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("parts").at(1).at("hidden") == false);

    const auto reset = s.sample.run({"stair", "look", "s1", "--reset"});
    REQUIRE(reset.exitCode == kExitOk);
    CHECK(reset.answer.at("result").at("customised") == false);
    CHECK(reset.answer.at("result").at("slots").at(0).at("material").is_null());
}

TEST_CASE("the stair look commands refuse a stair built from steps and an unknown stair", "[cli][stair][asset][look]") {
    StairAssetSample s("stair-asset-nolook");
    REQUIRE(s.sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);
    CHECK(errorCode(s.sample.run({"stair", "look", "s1"})) == "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "look", "s1", "--reset"})) == "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "material", "s1", "--slot", "Wood", "--material", "none"})) ==
          "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "hide", "s1", "--part", "rail_01"})) == "invalid_value");
    CHECK(errorCode(s.sample.run({"stair", "look", "s9"})) == "not_found");
}
