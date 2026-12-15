#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// Writes one asset folder by hand with the given info and indexes it.
void writeAsset(const std::filesystem::path& library, plynth::AssetInfo info) {
    plynth::Status status;
    auto catalog = plynth::AssetCatalog::open(plynth::libraryPaths(library), status);
    REQUIRE(status.ok());
    const auto folder = catalog->paths().assetItems / info.id;
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "asset.blend", std::ios::binary) << "x";
    info.source.kind = "local_file";
    info.source.reference = info.id + ".obj";
    info.source.importedAt = plynth::sessionNow();
    info.triangles = 12;
    info.blendBytes = 1;
    info.blenderVersion = "5.2.0";
    REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
    REQUIRE(catalog->indexAsset(info).ok());
}

// An asset with a name, categories and a size.
plynth::AssetInfo asset(const std::string& id, const std::vector<std::string>& categories, plynth::AssetSize size) {
    plynth::AssetInfo info;
    info.id = id;
    info.name = id;
    info.categories = categories;
    info.size = size;
    return info;
}

// A library with a chair, a pendant whose light sits in its one bulb and a sconce that was never checked.
void makeLibrary(const TempFolder& temp) {
    const auto library = temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    writeAsset(library, asset("chair", {"chair"}, {0.5, 0.5, 0.9}));

    plynth::AssetInfo pendant = asset("pendant", {"lamp"}, {0.3, 0.3, 0.7});
    pendant.materials = {"Bulb", "Metal"};
    plynth::AssetMount mount;
    mount.kind = plynth::MountKind::Ceiling;
    mount.face = plynth::MountFace::Top;
    mount.confidence = 0.9;
    mount.reason = "A canopy plate on top.";
    pendant.mount = mount;
    plynth::AssetPiece bulb;
    bulb.centre = {0.0, 0.0, 0.06};
    bulb.size = {0.08, 0.08, 0.08};
    bulb.area = 0.0384;
    pendant.pieces = std::vector<plynth::AssetMaterialPieces>{{"Bulb", {bulb}}};
    plynth::AssetLight light;
    light.offset = {0.0, 0.0, 0.06};
    light.radius = 0.04;
    light.bulbSlots = {"Bulb"};
    pendant.lights = {light};
    writeAsset(library, pendant);

    plynth::AssetInfo sconce = asset("sconce", {"lamp"}, {0.12, 0.15, 0.2});
    sconce.materials = {"Bulb", "Metal"};
    writeAsset(library, sconce);
}

}

TEST_CASE("assets lamps reports every lamp's mount, bulbs and lights", "[cli][assets][lamps]") {
    SettingsReset reset;
    TempFolder temp("assets-lamps");
    makeLibrary(temp);

    const auto all = runChecked({"assets", "lamps"});
    REQUIRE(all.exitCode == kExitOk);
    const auto& result = all.answer.at("result");
    CHECK(result.at("count") == 2);
    CHECK(result.at("with_problems") == 1);
    REQUIRE(result.at("lamps").size() == 2);
    const auto& pendant = result.at("lamps").at(0).at("asset") == "pendant" ? result.at("lamps").at(0) : result.at("lamps").at(1);
    const auto& sconce = result.at("lamps").at(0).at("asset") == "sconce" ? result.at("lamps").at(0) : result.at("lamps").at(1);
    CHECK(pendant.at("ok") == true);
    CHECK(pendant.at("mount").at("kind") == "ceiling");
    CHECK(pendant.at("mount").at("face") == "top");
    CHECK(pendant.at("bulbs").size() == 1);
    REQUIRE(pendant.at("lights").size() == 1);
    CHECK(pendant.at("lights").at(0).at("shape") == "point");
    CHECK(pendant.at("problems").empty());
    CHECK(pendant.at("notes").empty());
    CHECK(sconce.at("ok") == false);
    CHECK(sconce.at("mount").is_null());
    REQUIRE(sconce.at("problems").size() == 2);
    CHECK(sconce.at("problems").at(0).at("code") == "not_checked");
    CHECK(sconce.at("problems").at(1).at("code") == "no_light");

    const auto problems = runChecked({"assets", "lamps", "--problems"});
    REQUIRE(problems.exitCode == kExitOk);
    REQUIRE(problems.answer.at("result").at("lamps").size() == 1);
    CHECK(problems.answer.at("result").at("lamps").at(0).at("asset") == "sconce");
}

TEST_CASE("assets lamps reports the assets it is given, lamps or not, and refuses an unknown one", "[cli][assets][lamps]") {
    SettingsReset reset;
    TempFolder temp("assets-lamps-ids");
    makeLibrary(temp);

    const auto chair = runChecked({"assets", "lamps", "chair"});
    REQUIRE(chair.exitCode == kExitOk);
    REQUIRE(chair.answer.at("result").at("lamps").size() == 1);
    CHECK(chair.answer.at("result").at("lamps").at(0).at("asset") == "chair");
    CHECK(chair.answer.at("result").at("lamps").at(0).at("ok") == false);

    CHECK(errorCode(runChecked({"assets", "lamps", "pendant", "nothing"})) == "not_found");
}
