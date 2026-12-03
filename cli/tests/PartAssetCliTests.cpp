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
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::MaterialLibrary;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Writes one asset folder by hand with a size, two slots and two parts, and indexes it.
void makePartAsset(const std::filesystem::path& library, const std::string& id, plynth::AssetSize size) {
    plynth::Status status;
    auto catalog = plynth::AssetCatalog::open(plynth::libraryPaths(library), status);
    REQUIRE(status.ok());
    const auto folder = catalog->paths().assetItems / id;
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "asset.blend", std::ios::binary) << "x";
    plynth::AssetInfo info;
    info.id = id;
    info.name = id;
    info.categories = {"decor"};
    info.source.kind = "local_file";
    info.source.reference = id + ".obj";
    info.source.importedAt = plynth::sessionNow();
    info.size = size;
    info.triangles = 160;
    info.blendBytes = 1;
    info.blenderVersion = "5.2.0";
    info.materials = {"Stone", "Metal"};
    info.parts = std::vector<plynth::AssetPart>{{"shaft_01", {"Stone"}, 100}, {"ring_01", {"Metal"}, 50}};
    REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
    REQUIRE(catalog->indexAsset(info).ok());
}

// A project with the square drawn, the material library, a measured pillar and an unmeasured asset.
struct PartAssetSample {
    explicit PartAssetSample(const std::string& name) : sample(name), library(name + "-lib") {
        makePartAsset(library.root, "pillar", {0.3, 0.3, 2.6});
        makePartAsset(library.root, "raw_asset", {0.0, 0.0, 0.0});
        sample.drawSquare();
    }

    Sample sample;
    MaterialLibrary library;
};

}

TEST_CASE("column add and set take an asset and show it, and none takes it off", "[cli][partasset]") {
    PartAssetSample s("part-asset-column");
    const auto added = s.sample.run({"column", "add", "--x", "3", "--y", "3", "--asset", "pillar"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& asset = added.answer.at("result").at("asset");
    CHECK(asset.at("id") == "pillar");
    CHECK_THAT(asset.at("size").at("height").get<double>(), WithinAbs(2.6, 1e-9));
    CHECK(readFile(s.sample.folder / "plan.json").find("pillar") != std::string::npos);
    const std::string id = added.answer.at("result").at("id").get<std::string>();

    const auto off = s.sample.run({"column", "set", id, "--asset", "none"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("asset").is_null());
}

TEST_CASE("part roles, part asset and part look work for a column", "[cli][partasset]") {
    PartAssetSample s("part-asset-generic");
    const auto added = s.sample.run({"column", "add", "--x", "3", "--y", "3"});
    REQUIRE(added.exitCode == kExitOk);
    const std::string id = added.answer.at("result").at("id").get<std::string>();

    const auto roles = s.sample.run({"part", "roles", id});
    REQUIRE(roles.exitCode == kExitOk);
    REQUIRE(roles.answer.at("result").at("roles").size() == 1);
    CHECK(roles.answer.at("result").at("roles")[0].at("role") == "column");
    CHECK(roles.answer.at("result").at("roles")[0].at("fit") == "post");
    CHECK(roles.answer.at("result").at("roles")[0].at("asset").is_null());

    const auto put = s.sample.run({"part", "asset", id, "--asset", "pillar"});
    REQUIRE(put.exitCode == kExitOk);
    CHECK(put.answer.at("result").at("roles")[0].at("asset").at("id") == "pillar");

    const auto material = s.sample.run({"part", "look", id, "--slot", "Stone", "--material", "red_brick"});
    REQUIRE(material.exitCode == kExitOk);
    CHECK(material.answer.at("result").at("customised") == true);
    const auto hidden = s.sample.run({"part", "look", id, "--hide", "ring_01"});
    REQUIRE(hidden.exitCode == kExitOk);
    const auto shown = s.sample.run({"part", "look", id});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("slots")[0].at("material") == "red_brick");
    bool ringHidden = false;
    for (const auto& part : shown.answer.at("result").at("parts")) {
        if (part.at("part") == "ring_01") {
            ringHidden = part.at("hidden").get<bool>();
        }
    }
    CHECK(ringHidden);

    const auto same = s.sample.run({"part", "asset", id, "--role", "column", "--asset", "pillar"});
    REQUIRE(same.exitCode == kExitOk);
    CHECK_FALSE(same.answer.at("result").at("roles")[0].at("asset").at("materials").empty());

    const auto reset = s.sample.run({"part", "look", id, "--reset"});
    REQUIRE(reset.exitCode == kExitOk);
    CHECK(reset.answer.at("result").at("customised") == false);

    const auto none = s.sample.run({"part", "asset", id, "--asset", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("roles")[0].at("asset").is_null());
}

TEST_CASE("the part commands refuse an unknown part, role, asset or slot and change nothing", "[cli][partasset]") {
    PartAssetSample s("part-asset-refuse");
    const auto added = s.sample.run({"column", "add", "--x", "3", "--y", "3"});
    REQUIRE(added.exitCode == kExitOk);
    const std::string id = added.answer.at("result").at("id").get<std::string>();
    const auto before = readFile(s.sample.folder / "plan.json");

    CHECK(errorCode(s.sample.run({"part", "roles", "nothing"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "asset", "nothing", "--asset", "pillar"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "asset", id, "--role", "post", "--asset", "pillar"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "asset", id, "--asset", "no_such_asset"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "asset", id, "--asset", "raw_asset"})) == "invalid_value");
    CHECK(errorCode(s.sample.run({"part", "look", id})) == "invalid_value");
    CHECK(errorCode(s.sample.run({"column", "set", id, "--asset", "raw_asset"})) == "invalid_value");
    CHECK(readFile(s.sample.folder / "plan.json") == before);

    REQUIRE(s.sample.run({"part", "asset", id, "--asset", "pillar"}).exitCode == kExitOk);
    CHECK(errorCode(s.sample.run({"part", "look", id, "--slot", "Glass", "--material", "red_brick"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "look", id, "--hide", "nothing_01"})) == "not_found");
    CHECK(errorCode(s.sample.run({"part", "look", id, "--slot", "Stone"})) == "bad_arguments");
}

TEST_CASE("the 0.4.0 part commands take an asset option", "[cli][partasset]") {
    PartAssetSample s("part-asset-kinds");
    const auto pergola = s.sample.run({"pergola", "add", "--points", "7,1", "11,1", "11,4", "7,4", "--post-asset", "pillar"});
    REQUIRE(pergola.exitCode == kExitOk);
    CHECK(pergola.answer.at("result").at("post_asset").at("id") == "pillar");
    CHECK(pergola.answer.at("result").at("asset").is_null());
    const auto awning = s.sample.run({"awning", "add", "--wall", "w1", "--asset", "pillar"});
    REQUIRE(awning.exitCode == kExitOk);
    CHECK(awning.answer.at("result").at("asset").at("id") == "pillar");
    const auto band = s.sample.run({"band", "add", "--asset", "pillar"});
    REQUIRE(band.exitCode == kExitOk);
    CHECK(band.answer.at("result").at("asset").at("id") == "pillar");
    const auto frame = s.sample.run({"frame", "add", "--wall", "w1", "--start", "1", "--end", "3", "--asset", "pillar"});
    REQUIRE(frame.exitCode == kExitOk);
    CHECK(frame.answer.at("result").at("asset").at("id") == "pillar");
    const auto window = s.sample.run({"opening", "add", "--wall", "w1", "--offset", "2", "--type", "window"});
    REQUIRE(window.exitCode == kExitOk);
    const std::string opening = window.answer.at("result").at("id").get<std::string>();
    const auto surround = s.sample.run({"opening", "set", opening, "--surround", "on", "--surround-asset", "pillar"});
    REQUIRE(surround.exitCode == kExitOk);
    CHECK(surround.answer.at("result").at("surround").at("asset") == "pillar");
    const auto roles = s.sample.run({"part", "roles", opening});
    REQUIRE(roles.exitCode == kExitOk);
    CHECK(roles.answer.at("result").at("roles")[0].at("role") == "surround");
}
