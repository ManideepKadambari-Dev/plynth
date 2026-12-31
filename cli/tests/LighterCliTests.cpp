#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/native/NativeScene.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// Writes a flat board of 1 by 1 metre cut into 40 by 40 squares.
void writeBoard(const std::filesystem::path& file) {
    constexpr int kSteps = 40;
    plynth::NativeMesh mesh;
    mesh.name = "board";
    mesh.uvs.resize(1);
    for (int j = 0; j <= kSteps; ++j) {
        for (int i = 0; i <= kSteps; ++i) {
            const float x = static_cast<float>(i) / kSteps;
            const float y = static_cast<float>(j) / kSteps;
            mesh.positions.push_back({x, y, 0.0f});
            mesh.normals.push_back({0.0f, 0.0f, 1.0f});
            mesh.uvs[0].push_back({x, y});
        }
    }
    for (int j = 0; j < kSteps; ++j) {
        for (int i = 0; i < kSteps; ++i) {
            const std::uint32_t a = static_cast<std::uint32_t>(j * (kSteps + 1) + i);
            const std::uint32_t up = a + kSteps + 1;
            for (const std::uint32_t index : {a, a + 1, up + 1, a, up + 1, up}) {
                mesh.indices.push_back(index);
            }
        }
    }
    mesh.submeshes.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), "wood"});
    plynth::setMeshHash(mesh);
    plynth::NativeScene scene;
    scene.building = "board";
    plynth::NativeInstance instance;
    instance.mesh = plynth::addSceneMesh(scene, std::move(mesh));
    instance.object = "board";
    instance.kind = "item";
    instance.group = "props";
    scene.instances.push_back(instance);
    REQUIRE(plynth::writeGlb(scene, file).ok());
}

// A library with a converted board of 3200 triangles and a chair that is not converted.
void makeLibrary(const TempFolder& temp) {
    const auto library = temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    plynth::Status status;
    auto catalog = plynth::AssetCatalog::open(plynth::libraryPaths(library), status);
    REQUIRE(status.ok());
    for (const char* id : {"board", "chair"}) {
        const auto folder = catalog->paths().assetItems / id;
        std::filesystem::create_directories(folder);
        plynth::AssetInfo info;
        info.id = id;
        info.name = id;
        info.source.kind = "local_file";
        info.source.reference = std::string(id) + ".obj";
        info.source.importedAt = plynth::sessionNow();
        info.size = {1.0, 1.0, 0.1};
        info.triangles = std::string(id) == "board" ? 3200 : 12;
        info.blendBytes = 1;
        info.blenderVersion = "5.2.0";
        REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
        REQUIRE(catalog->indexAsset(info).ok());
    }
    writeBoard(catalog->paths().assetItems / "board" / "asset.glb");
}

}

TEST_CASE("a lighter copy is made, shown, accepted and dropped from the command line", "[cli][assets][lighter]") {
    const SettingsReset reset;
    const TempFolder temp("lighter-steps");
    makeLibrary(temp);

    const auto none = runChecked({"assets", "lighter", "show", "board"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("state") == "none");
    CHECK(none.answer.at("result").at("copy").is_null());
    CHECK(runChecked({"assets", "lighter", "list"}).answer.at("result").at("count") == 0);
    CHECK(runChecked({"assets", "lighter", "list", "--all"}).answer.at("result").at("count") == 2);

    const auto made = runChecked({"assets", "lighter", "make", "board", "--distance", "0.2", "--normal", "5", "--uv-shift", "1"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& entry = made.answer.at("result");
    CHECK(entry.at("state") == "made");
    CHECK(entry.at("in_use") == "asset.glb");
    CHECK(entry.at("original").at("triangles") == 3200);
    CHECK(entry.at("copy").at("triangles").get<long long>() < 1600);
    CHECK(entry.at("copy").at("distance_mm") == 0.2);
    CHECK(entry.at("copy").at("normal_degrees") == 5.0);
    CHECK(entry.at("copy").at("uv_shift_mm") == 1.0);
    CHECK(entry.at("copy").at("worst_distance_mm").get<double>() <= 0.2);
    CHECK(made.progress.find("\"stage\":\"lighter\"") != std::string::npos);
    CHECK(runChecked({"assets", "lighter", "make", "board", "--quiet"}).progress.empty());

    const auto accepted = runChecked({"assets", "lighter", "accept", "board"});
    REQUIRE(accepted.exitCode == kExitOk);
    CHECK(accepted.answer.at("result").at("state") == "accepted");
    CHECK(accepted.answer.at("result").at("in_use") == "asset-light.glb");
    const auto list = runChecked({"assets", "lighter", "list"});
    REQUIRE(list.answer.at("result").at("count") == 1);
    CHECK(list.answer.at("result").at("heavy") == 0);
    CHECK(list.answer.at("result").at("assets").at(0).at("asset") == "board");

    const auto original = runChecked({"assets", "lighter", "original", "board"});
    REQUIRE(original.exitCode == kExitOk);
    CHECK(original.answer.at("result").at("state") == "made");
    const auto removed = runChecked({"assets", "lighter", "original", "board", "--remove"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("state") == "none");
}

TEST_CASE("the lighter commands refuse what they cannot do", "[cli][assets][lighter]") {
    const SettingsReset reset;
    CHECK(errorCode(runChecked({"assets", "lighter", "list"})) == "no_library");
    const TempFolder temp("lighter-refuse");
    makeLibrary(temp);
    CHECK(errorCode(runChecked({"assets", "lighter", "make"})) == "bad_arguments");
    CHECK(errorCode(runChecked({"assets", "lighter", "make", "chair"})) == "not_found");
    CHECK(errorCode(runChecked({"assets", "lighter", "make", "nothing"})) == "not_found");
    CHECK(errorCode(runChecked({"assets", "lighter", "make", "board", "--distance", "5"})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "lighter", "accept", "board"})) == "not_found");
}
