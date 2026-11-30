#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::MaterialLibrary;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Writes one asset folder by hand with its material slots and, when given, its parts, and indexes it.
void makeLookAsset(const std::filesystem::path& library, const std::string& id, std::vector<std::string> slots,
                   std::optional<std::vector<plynth::AssetPart>> parts) {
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
    info.size = {2.0, 0.9, 0.85};
    info.triangles = 160;
    info.blendBytes = 1;
    info.blenderVersion = "5.2.0";
    info.materials = std::move(slots);
    info.parts = std::move(parts);
    REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
    REQUIRE(catalog->indexAsset(info).ok());
}

// A project with a living room, the material library, a sofa with two slots and three parts (i1) and an old
// asset without parts (i2).
struct LookSample {
    explicit LookSample(const std::string& name) : sample(name), library(name + "-lib") {
        makeLookAsset(library.root, "sofa", {"Fabric", "Wood"},
                      std::vector<plynth::AssetPart>{{"sofa_01", {"Fabric"}, 100}, {"sofa_02", {"Wood"}, 50},
                                                     {"sofa_03", {"Fabric"}, 10}});
        makeLookAsset(library.root, "old", {"Fabric"}, std::nullopt);
        sample.drawRoomSquare();
        REQUIRE(sample.run({"place", "sofa", "--x", "2", "--y", "5"}).exitCode == kExitOk);
        REQUIRE(sample.run({"place", "old", "--x", "4", "--y", "5"}).exitCode == kExitOk);
    }

    Sample sample;
    MaterialLibrary library;
};

}

TEST_CASE("item look lists the slots and parts of an unchanged asset item", "[cli][item][look]") {
    LookSample s("look-list");
    const auto out = s.sample.run({"item", "look", "i1"});
    REQUIRE(out.exitCode == kExitOk);
    CHECK(out.answer.at("command") == "item look");
    const auto& result = out.answer.at("result");
    CHECK(result.at("item") == "i1");
    CHECK(result.at("asset") == "sofa");
    CHECK(result.at("parts_known") == true);
    CHECK(result.at("customised") == false);
    REQUIRE(result.at("slots").size() == 2);
    CHECK(result.at("slots").at(0).at("slot") == "Fabric");
    CHECK(result.at("slots").at(0).at("material").is_null());
    REQUIRE(result.at("parts").size() == 3);
    CHECK(result.at("parts").at(0).at("part") == "sofa_01");
    CHECK(result.at("parts").at(0).at("hidden") == false);
    CHECK(result.at("parts").at(0).at("materials").at(0) == "Fabric");
}

TEST_CASE("item material and item hide change the look, save it and show it", "[cli][item][look]") {
    LookSample s("look-set");
    const auto set = s.sample.run({"item", "material", "i1", "--slot", "Fabric", "--material", "red_brick"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "item material");
    CHECK(set.answer.at("result").at("slots").at(0).at("material") == "red_brick");
    CHECK(set.answer.at("result").at("customised") == true);

    const auto hidden = s.sample.run({"item", "hide", "i1", "--part", "sofa_03"});
    REQUIRE(hidden.exitCode == kExitOk);
    CHECK(hidden.answer.at("command") == "item hide");
    CHECK(hidden.answer.at("result").at("parts").at(2).at("hidden") == true);

    const std::string text = readFile(s.sample.folder / "plan.json");
    CHECK(text.find("red_brick") != std::string::npos);
    CHECK(text.find("sofa_03") != std::string::npos);

    const auto look = s.sample.run({"item", "look", "i1"});
    CHECK(look.answer.at("result").at("slots").at(0).at("material") == "red_brick");
    CHECK(look.answer.at("result").at("parts").at(2).at("hidden") == true);
    CHECK(look.answer.at("result").at("parts").at(0).at("hidden") == false);

    const auto shown = s.sample.run({"item", "hide", "i1", "--part", "sofa_03", "--show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("parts").at(2).at("hidden") == false);

    const auto cleared = s.sample.run({"item", "material", "i1", "--slot", "Fabric", "--material", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("slots").at(0).at("material").is_null());
    CHECK(cleared.answer.at("result").at("customised") == false);
}

TEST_CASE("item look --reset takes every material and hidden part off at once", "[cli][item][look]") {
    LookSample s("look-reset");
    REQUIRE(s.sample.run({"item", "material", "i1", "--slot", "Wood", "--material", "oak_planks"}).exitCode == kExitOk);
    REQUIRE(s.sample.run({"item", "hide", "i1", "--part", "sofa_01"}).exitCode == kExitOk);
    const auto reset = s.sample.run({"item", "look", "i1", "--reset"});
    REQUIRE(reset.exitCode == kExitOk);
    CHECK(reset.answer.at("result").at("customised") == false);
    CHECK(reset.answer.at("result").at("parts").at(0).at("hidden") == false);
    const std::string text = readFile(s.sample.folder / "plan.json");
    CHECK(text.find("oak_planks") == std::string::npos);
    CHECK(text.find("sofa_01") == std::string::npos);
}

TEST_CASE("item material and item hide refuse what the asset or the library does not have", "[cli][item][look]") {
    LookSample s("look-refuse");
    const std::string before = readFile(s.sample.folder / "plan.json");

    const auto slot = s.sample.run({"item", "material", "i1", "--slot", "Leather", "--material", "red_brick"});
    CHECK(slot.exitCode == kExitFailed);
    CHECK(errorCode(slot) == "not_found");

    const auto material = s.sample.run({"item", "material", "i1", "--slot", "Fabric", "--material", "no_such"});
    CHECK(material.exitCode == kExitFailed);

    const auto part = s.sample.run({"item", "hide", "i1", "--part", "legs"});
    CHECK(part.exitCode == kExitFailed);
    CHECK(errorCode(part) == "not_found");

    const auto old = s.sample.run({"item", "hide", "i2", "--part", "x"});
    CHECK(old.exitCode == kExitFailed);
    CHECK(errorCode(old) == "invalid_value");

    const auto missing = s.sample.run({"item", "look", "i99"});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");

    CHECK(readFile(s.sample.folder / "plan.json") == before);
}

TEST_CASE("item look of an asset without parts lists the slots and says the parts are unknown", "[cli][item][look]") {
    LookSample s("look-old");
    const auto out = s.sample.run({"item", "look", "i2"});
    REQUIRE(out.exitCode == kExitOk);
    CHECK(out.answer.at("result").at("parts_known") == false);
    CHECK(out.answer.at("result").at("parts").empty());
    CHECK(out.answer.at("result").at("slots").size() == 1);
    const auto set = s.sample.run({"item", "material", "i2", "--slot", "Fabric", "--material", "grey_tile"});
    CHECK(set.exitCode == kExitOk);
}

TEST_CASE("item material and item hide need their options", "[cli][item][look]") {
    LookSample s("look-args");
    CHECK(s.sample.run({"item", "material", "i1", "--material", "grey_tile"}).exitCode == kExitBadArguments);
    CHECK(s.sample.run({"item", "material", "i1", "--slot", "Fabric"}).exitCode == kExitBadArguments);
    CHECK(s.sample.run({"item", "hide", "i1"}).exitCode == kExitBadArguments);
}
