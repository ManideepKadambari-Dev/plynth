#include <catch2/catch_test_macros.hpp>

#include "NativeTestScenes.h"

#include <plynth/core/native/Parity.h>

#include <algorithm>
#include <filesystem>

using namespace plynth;
using namespace plynth::testscenes;

namespace {

bool contains(const std::vector<std::string>& list, const std::string& name) {
    return std::find(list.begin(), list.end(), name) != list.end();
}

const ParityCheck* find(const ParityReport& report, const std::string& check, const std::string& kind) {
    for (const auto& c : report.checks)
        if (c.check == check && c.kind == kind)
            return &c;
    return nullptr;
}

}

TEST_CASE("two equal scenes pass every check", "[native][parity]") {
    const NativeScene a = twoFloorScene();
    const ParityReport report = compareScenes(a, a);
    CHECK(report.passed);
    CHECK(report.failedKinds.empty());
    CHECK(contains(report.passedKinds, "walls"));
    CHECK(contains(report.passedKinds, "slab"));
    REQUIRE(find(report, "bounds", "walls"));
    REQUIRE(find(report, "hausdorff", "walls"));
    REQUIRE(find(report, "counts", "walls"));
    REQUIRE(find(report, "texel_density", "walls"));
    REQUIRE(find(report, "hard_edges", "walls"));
}

TEST_CASE("a moved wall fails and the kind is named", "[native][parity]") {
    const NativeScene blender = twoFloorScene();
    NativeScene native = blender;
    native.instances[0].transform[12] += 0.05;
    const ParityReport report = compareScenes(blender, native);
    CHECK_FALSE(report.passed);
    CHECK(contains(report.failedKinds, "walls"));
    CHECK(contains(report.passedKinds, "slab"));
    const ParityCheck* bounds = find(report, "bounds", "walls");
    REQUIRE(bounds);
    CHECK_FALSE(bounds->passed);
    CHECK(bounds->value > 0.04);
    CHECK_FALSE(bounds->message.empty());
}

TEST_CASE("a difference inside the limits passes", "[native][parity]") {
    const NativeScene blender = twoFloorScene();
    NativeScene native = blender;
    native.instances[0].transform[12] += 0.0002;
    CHECK(compareScenes(blender, native).passed);
}

TEST_CASE("a changed triangle count fails the counts check", "[native][parity]") {
    const NativeScene blender = twoFloorScene();
    NativeScene native = blender;
    native.meshes[3] = gridMesh("SM_Far", 4, 10, "far2");
    const ParityReport report = compareScenes(blender, native);
    const ParityCheck* counts = find(report, "counts", "far");
    REQUIRE(counts);
    CHECK_FALSE(counts->passed);
    CHECK(contains(report.failedKinds, "far"));
}

TEST_CASE("a kind missing from the native build fails", "[native][parity]") {
    const NativeScene blender = twoFloorScene();
    NativeScene native = blender;
    native.instances.erase(std::remove_if(native.instances.begin(), native.instances.end(),
                                          [](const NativeInstance& i) { return i.kind == "slab"; }),
                           native.instances.end());
    const ParityReport report = compareScenes(blender, native);
    CHECK(contains(report.failedKinds, "slab"));
}

TEST_CASE("overlapping lightmap UVs fail the uv overlap check", "[native][parity]") {
    const NativeScene blender = twoFloorScene();
    NativeScene native = blender;
    NativeMesh& wall = native.meshes[0];
    wall.uvs.push_back(std::vector<Float2>(wall.positions.size(), Float2{0.25f, 0.25f}));
    for (std::size_t i = 0; i < wall.uvs[1].size(); ++i)
        wall.uvs[1][i] = Float2{0.1f + 0.5f * float(i % 2), 0.1f + 0.5f * float((i / 2) % 2)};
    const ParityReport report = compareScenes(blender, native);
    const ParityCheck* overlap = find(report, "uv_overlap", "walls");
    REQUIRE(overlap);
    CHECK(overlap->value > 0.0);
    CHECK_FALSE(overlap->passed);
}

TEST_CASE("the cameras cover the sides, the top, a corner and every floor", "[native][parity]") {
    const auto cameras = parityCameras(twoFloorScene());
    REQUIRE(cameras.size() == 8);
    CHECK(cameras[0].name == "front");
    CHECK(cameras[5].name == "corner");
    CHECK(cameras[6].name == "inside_f1");
    CHECK(cameras[7].name == "inside_f2");
    CHECK(cameras[0].position.y < cameras[0].target.y);
    CHECK(parityCameras(NativeScene{}).empty());
}

TEST_CASE("equal pictures pass and a shifted block fails the outline", "[native][parity][picture]") {
    const auto folder = std::filesystem::temp_directory_path() / "plynth_parity_pictures";
    std::filesystem::create_directories(folder);
    const auto a = (folder / "a.bmp").string();
    const auto b = (folder / "b.bmp").string();
    const auto c = (folder / "c.bmp").string();
    writeBlockBmp(a, 64, 10, 10, 30);
    writeBlockBmp(b, 64, 10, 10, 30);
    writeBlockBmp(c, 64, 30, 30, 30);

    ParityReport same;
    REQUIRE(comparePictures(a, b, "front", {}, same).ok());
    CHECK(same.passed);
    REQUIRE(find(same, "picture", "front"));
    REQUIRE(find(same, "silhouette", "front"));
    CHECK(find(same, "silhouette", "front")->value == 1.0);

    ParityReport moved;
    REQUIRE(comparePictures(a, c, "corner", {}, moved).ok());
    CHECK_FALSE(moved.passed);
    CHECK(contains(moved.failedKinds, "corner"));
    CHECK_FALSE(find(moved, "silhouette", "corner")->passed);

    ParityReport missing;
    CHECK_FALSE(comparePictures(a, (folder / "none.bmp").string(), "front", {}, missing).ok());
    std::filesystem::remove_all(folder);
}

TEST_CASE("the report becomes json", "[native][parity]") {
    const NativeScene a = twoFloorScene();
    const Json json = parityReportToJson(compareScenes(a, a));
    CHECK(json["passed"].get<bool>());
    CHECK(json["checks"].is_array());
    CHECK_FALSE(json["checks"].empty());
    for (const char* key : {"check", "kind", "value", "limit", "passed", "message"})
        CHECK(json["checks"][0].contains(key));
    CHECK(json["failed_kinds"].empty());
    CHECK_FALSE(json["passed_kinds"].empty());
}
