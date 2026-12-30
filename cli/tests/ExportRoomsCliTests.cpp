#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/Build.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/native/NativeBuild.h>
#include <plynth/core/native/NativeScene.h>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

namespace fs = std::filesystem;

using plynth::cli::kExitOk;
using plynth::cli::testing::Sample;

namespace {

struct SettingsReset {
    SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// A box mesh with faces that look out, in one slot.
plynth::NativeMesh boxOf(const std::string& name, plynth::Float3 low, plynth::Float3 high)
{
    using plynth::Float3;
    plynth::NativeMesh mesh;
    mesh.name = name;
    const Float3 c[8] = {{low.x, low.y, low.z},  {high.x, low.y, low.z},  {high.x, high.y, low.z},  {low.x, high.y, low.z},
                         {low.x, low.y, high.z}, {high.x, low.y, high.z}, {high.x, high.y, high.z}, {low.x, high.y, high.z}};
    const std::uint32_t faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    const Float3 normals[6] = {{0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}};
    mesh.uvs.emplace_back();
    for (int f = 0; f < 6; ++f) {
        for (const int k : {0, 1, 2, 0, 2, 3}) {
            const Float3 p = c[faces[f][k]];
            mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
            mesh.positions.push_back(p);
            mesh.normals.push_back(normals[f]);
            mesh.uvs[0].push_back({p.x + p.z, p.y + 2.0f * p.z});
        }
    }
    mesh.submeshes.push_back({0, 36, "Solid"});
    plynth::setMeshHash(mesh);
    return mesh;
}

}

TEST_CASE("export removes a wall end nobody can see and --keep-hidden-faces keeps it", "[cli][export][hidden]") {
    SettingsReset reset;
    Sample sample("hidden-cli");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    // Two walls, the end of one inside the other, take the place of what the build made.
    plynth::NativeScene scene;
    scene.building = "flat";
    plynth::NativeMaterial material;
    material.key = "Solid";
    material.slot = "Solid";
    material.hash = std::string(40, 'a');
    scene.materials = {material};
    int number = 0;
    for (const auto& [low, high] : {std::pair<plynth::Float3, plynth::Float3>{{0.0f, -0.1f, 0.0f}, {2.0f, 0.1f, 3.0f}},
                                    std::pair<plynth::Float3, plynth::Float3>{{1.9f, -2.0f, 0.0f}, {2.1f, 2.0f, 3.0f}}}) {
        plynth::NativeInstance wall;
        const std::string name = "Wall_" + std::to_string(++number);
        wall.mesh = plynth::addSceneMesh(scene, boxOf(name, low, high));
        wall.object = name;
        wall.kind = "walls";
        wall.id = "f1";
        wall.floor = "f1";
        wall.group = "shell";
        scene.instances.push_back(wall);
    }
    REQUIRE(plynth::writeGlb(scene, plynth::buildFolder(sample.folder) / std::string(plynth::kBuildGlbFileName)).ok());

    const auto removed = sample.run({"export", "--force"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("budget").at("hidden_faces_removed") == 1);
    CHECK(removed.answer.at("result").at("budget").at("hidden_triangles_removed") == 2);
    CHECK(removed.answer.at("result").at("budget").at("drawn_triangles") == 22);
    const auto kept = sample.run({"export", "--force", "--keep-hidden-faces"});
    REQUIRE(kept.exitCode == kExitOk);
    CHECK(kept.answer.at("result").at("budget").at("hidden_faces_removed") == 0);
    CHECK(kept.answer.at("result").at("budget").at("drawn_triangles") == 24);
}

TEST_CASE("export --split-interior cuts the building into outside and _Inside meshes natively", "[cli][export][zones][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-split");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto split = sample.run({"export", "--split-interior"});
    REQUIRE(split.exitCode == kExitOk);
    const auto& result = split.answer.at("result");
    REQUIRE(result.contains("interior_split"));
    CHECK(result.at("interior_split").at("inside_triangles").get<long long>() > 0);
    CHECK(result.at("interior_split").at("split_objects").get<long long>() >= 1);
    const auto plain = sample.run({"export"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("interior_split"));
}

TEST_CASE("export --exterior-only writes the outside only file and its data file natively", "[cli][export][zones][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-exterior");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto made = sample.run({"export", "--exterior-only"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& result = made.answer.at("result");
    REQUIRE(result.contains("exterior"));
    CHECK(fs::is_regular_file(plynth::pathFromUtf8(result.at("exterior").at("file").get<std::string>())));
    CHECK(fs::is_regular_file(plynth::pathFromUtf8(result.at("exterior").at("data").get<std::string>())));
    CHECK(result.at("exterior").at("triangles").get<long long>() > 0);
}

TEST_CASE("export --pack-orm and the budget work natively", "[cli][export][orm][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-orm");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto packed = sample.run({"export", "--pack-orm"});
    REQUIRE(packed.exitCode == kExitOk);
    const auto& result = packed.answer.at("result");
    REQUIRE(result.contains("budget"));
    CHECK(result.at("budget").at("drawn_triangles").get<long long>() > 0);
    REQUIRE(result.contains("weight"));
    const auto performance = sample.run({"export", "performance"});
    REQUIRE(performance.exitCode == kExitOk);
    CHECK(performance.answer.at("result").at("building").at("draw_calls").get<long long>() > 0);
}
