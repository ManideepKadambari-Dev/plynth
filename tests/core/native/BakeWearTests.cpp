#include "NativeTestScene.h"

#include "native/steps/BakeWear.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <fstream>
#include <iterator>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

NativeMesh flat(const std::string& name, const std::string& slot, std::array<Float3, 4> corners, Float3 normal)
{
    NativeMesh mesh;
    mesh.name = name;
    mesh.positions.assign(corners.begin(), corners.end());
    mesh.normals.assign(4, normal);
    mesh.uvs.push_back({Float2{0, 0}, Float2{1, 0}, Float2{1, 1}, Float2{0, 1}});
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.submeshes.push_back(NativeSubmesh{0, 6, slot});
    setMeshHash(mesh);
    return mesh;
}

struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Corner";
        scene.building = "Corner";
        for (const char* slot : {"floor_mat", "wall_mat", "chair_mat"}) {
            NativeMaterial m = plainMaterial(slot, slot);
            m.hash = std::string(40, static_cast<char>('a' + scene.materials.size()));
            scene.materials.push_back(std::move(m));
        }
        scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
        scene.tags = {"Plynth.Building"};
        // A floor of 4 by 4 metres with a wall standing on it, its foot a hand above the floor.
        add("f1_Floor", "slab", "shell", flat("SM_Floor", "floor_mat", {Float3{-2, -2, 0}, Float3{2, -2, 0}, Float3{2, 2, 0}, Float3{-2, 2, 0}}, Float3{0, 0, 1}));
        add("f1_Wall", "walls", "shell", flat("SM_Wall", "wall_mat", {Float3{0, -1, 0.1f}, Float3{0, 1, 0.1f}, Float3{0, 1, 2.1f}, Float3{0, -1, 2.1f}}, Float3{1, 0, 0}));
        // A chair placed twice.
        const std::size_t chair = addSceneMesh(scene, flat("SM_Chair", "chair_mat", {Float3{0, 0, 0}, Float3{0.4f, 0, 0}, Float3{0.4f, 0, 0.4f}, Float3{0, 0, 0.4f}}, Float3{0, -1, 0}));
        for (int i = 0; i < 2; ++i) {
            NativeInstance inst;
            inst.mesh = chair;
            inst.object = "f1_Chair" + std::to_string(i);
            inst.kind = "item";
            inst.id = "c" + std::to_string(i);
            inst.floor = "f1";
            inst.group = "props";
            inst.transform[12] = 1.5 + i;
            inst.transform[13] = 1.0;
            scene.instances.push_back(inst);
        }
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    void add(const std::string& object, const std::string& kind, const std::string& group, NativeMesh mesh)
    {
        NativeInstance inst;
        inst.mesh = addSceneMesh(scene, std::move(mesh));
        inst.object = object;
        inst.kind = kind;
        inst.id = object;
        inst.floor = "f1";
        inst.group = group;
        scene.instances.push_back(inst);
    }

    ExportRequest request() const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        return r;
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

// The colour layer of the mesh of a node in an exported file, with each point's place in Plynth axes. Empty when the mesh
// has none.
struct Layer {
    std::vector<std::array<float, 3>> places;
    std::vector<std::array<float, 4>> colours;
};

std::vector<float> accessorFloats(const nlohmann::json& doc, const std::vector<std::byte>& bin, int index, int components)
{
    const auto& accessor = doc["accessors"][static_cast<std::size_t>(index)];
    const auto& view = doc["bufferViews"][accessor["bufferView"].get<std::size_t>()];
    const std::size_t offset = view.value("byteOffset", std::size_t(0)) + accessor.value("byteOffset", std::size_t(0));
    const std::size_t count = accessor["count"].get<std::size_t>();
    std::vector<float> out(count * static_cast<std::size_t>(components));
    std::memcpy(out.data(), bin.data() + offset, out.size() * 4);
    return out;
}

Layer layerOf(const fs::path& file, const std::string& object)
{
    std::ifstream in(file, std::ios::binary);
    std::vector<std::byte> bytes;
    for (char c; in.get(c);) bytes.push_back(static_cast<std::byte>(c));
    const nlohmann::json doc = glbJson(bytes);
    std::uint32_t jsonSize = 0;
    std::memcpy(&jsonSize, bytes.data() + 12, 4);
    const std::size_t binAt = 20 + jsonSize + 8;
    const std::vector<std::byte> bin(bytes.begin() + static_cast<std::ptrdiff_t>(binAt), bytes.end());
    Layer layer;
    for (const auto& node : doc["nodes"]) {
        if (!node.contains("mesh") || node.value("name", std::string()) != object) continue;
        const auto& attributes = doc["meshes"][node["mesh"].get<std::size_t>()]["primitives"][0]["attributes"];
        CHECK_FALSE(attributes.contains("COLOR_0")); // a viewer would multiply the base colour by it
        if (!attributes.contains("_PLYNTH_SHAPE")) return layer;
        const std::vector<float> position = accessorFloats(doc, bin, attributes["POSITION"].get<int>(), 3);
        const std::vector<float> colour = accessorFloats(doc, bin, attributes["_PLYNTH_SHAPE"].get<int>(), 4);
        for (std::size_t i = 0; i + 2 < position.size(); i += 3) layer.places.push_back({position[i], -position[i + 2], position[i + 1]});
        for (std::size_t i = 0; i + 3 < colour.size(); i += 4) layer.colours.push_back({colour[i], colour[i + 1], colour[i + 2], colour[i + 3]});
        return layer;
    }
    return layer;
}

Layer exportedLayer(const ExportReport& report, const std::string& object)
{
    for (const fs::path& file : report.files) {
        Layer layer = layerOf(file, object);
        if (!layer.colours.empty()) return layer;
    }
    return {};
}

std::array<float, 4> colourAt(const Layer& layer, float x, float y, float z)
{
    for (std::size_t i = 0; i < layer.places.size(); ++i) {
        const auto& p = layer.places[i];
        if (std::fabs(p[0] - x) < 1e-4f && std::fabs(p[1] - y) < 1e-4f && std::fabs(p[2] - z) < 1e-4f) return layer.colours[i];
    }
    return {-1, -1, -1, -1};
}

}

TEST_CASE("occlusion, thickness and edge values follow the rays and the bend", "[core][native][wear][nx339]") {
    using namespace nativewear;
    CHECK(occlusion({}, 1.0) == Approx(1.0));
    CHECK(occlusion({-1.0, -1.0}, 1.0) == Approx(1.0));
    CHECK(occlusion({0.5, -1.0}, 1.0) == Approx(0.75));
    CHECK(occlusion({0.0, 0.0}, 1.0) == Approx(0.0));
    CHECK(thickness(-1.0, 0.5) == Approx(1.0));
    CHECK(thickness(0.25, 0.5) == Approx(0.5));
    CHECK(thickness(2.0, 0.5) == Approx(1.0));
    CHECK(edgeValue(0.0) == Approx(0.5));
    CHECK(edgeValue(0.02) == Approx(0.5));
    CHECK(edgeValue(std::acos(0.0)) == Approx(1.0));
    CHECK(edgeValue(-std::acos(0.0)) == Approx(0.0));
    const auto rays = hemisphere(kRays);
    REQUIRE(rays.size() == static_cast<std::size_t>(kRays));
    for (const auto& d : rays) {
        CHECK(d[2] >= 0.0);
        CHECK(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) == Approx(1.0));
    }
    CHECK(hemisphere(kRays) == rays);
}

TEST_CASE("the edges of a box are convex and the corner of a floor and a wall is concave", "[core][native][wear][nx339]") {
    using namespace nativewear;
    const NativeMesh box = cubeMesh("SM_Box", 1.0f);
    const std::vector<double> convex = edgeAngles(box);
    REQUIRE(convex.size() == 8);
    for (const double a : convex) CHECK(a == Approx(std::acos(0.0)).margin(1e-6));

    NativeMesh corner;
    corner.positions = {Float3{0, 0, 0}, Float3{2, 0, 0}, Float3{2, 2, 0}, Float3{0, 2, 0}, Float3{0, 0, 0}, Float3{0, 0, 2}, Float3{2, 0, 2}, Float3{2, 0, 0}};
    corner.indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    const std::vector<double> angles = edgeAngles(corner);
    CHECK(angles[0] == Approx(-std::acos(0.0)).margin(1e-6));
    CHECK(angles[1] == Approx(-std::acos(0.0)).margin(1e-6));
    CHECK(angles[4] == angles[0]);
    CHECK(angles[2] == Approx(0.0).margin(1e-9));
}

TEST_CASE("the wear bake gives every mesh a colour layer and darkens the corner where a wall meets the floor", "[core][native][wear][export][nx339]") {
    Fixture f("wear-export");
    const ExportReport plain = runExport(f.request());
    requireOk(plain.status);
    CHECK_FALSE(plain.budget.sheets.contains("bake_wear"));
    CHECK(exportedLayer(plain, "f1_Wall").colours.empty());

    ExportRequest r = f.request();
    r.settings.shaping.bakeWear = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK(report.formatNotes.empty());
    REQUIRE(report.budget.sheets.contains("bake_wear"));
    const auto& wear = report.budget.sheets.at("bake_wear");
    CHECK(wear.at("layer") == "Plynth_Shape");
    CHECK(wear.at("objects") == 2);
    CHECK(wear.at("neutral") == 1);
    CHECK(wear.at("vertices") == 8);
    CHECK(wear.at("rays").get<long long>() == 8 * (nativewear::kRays + 1));

    const Layer wall = exportedLayer(report, "f1_Wall");
    REQUIRE(wall.colours.size() == 4);
    const auto foot = colourAt(wall, 0, -1, 0.1f);
    const auto head = colourAt(wall, 0, -1, 2.1f);
    CHECK(foot[0] < 0.8f);
    CHECK(foot[0] > 0.0f);
    CHECK(head[0] == Approx(1.0f));
    CHECK(foot[1] == Approx(0.5f));
    CHECK(foot[3] == Approx(1.0f));
    CHECK(foot[2] == Approx(1.0f));

    // A chair placed twice shares one mesh, so it gets the neutral layer.
    const Layer chair = exportedLayer(report, "f1_Chair0");
    REQUIRE(chair.colours.size() == 4);
    for (const auto& c : chair.colours) {
        CHECK(c[0] == Approx(1.0f));
        CHECK(c[1] == Approx(0.5f));
        CHECK(c[2] == Approx(1.0f));
        CHECK(c[3] == Approx(1.0f));
    }
}

TEST_CASE("the wear bake is the same every time and the shared options switch it on", "[core][native][wear][export][nx339]") {
    Fixture f("wear-shared");
    ExportOptions options;
    options.shared.bakeWear = true;
    requireOk(writeExportOptions(f.dir.path(), options));
    const ExportReport first = runExport(f.request());
    requireOk(first.status);
    REQUIRE(first.budget.sheets.contains("bake_wear"));
    const Layer a = exportedLayer(first, "f1_Wall");
    const ExportReport second = runExport(f.request());
    requireOk(second.status);
    const Layer b = exportedLayer(second, "f1_Wall");
    REQUIRE_FALSE(a.colours.empty());
    CHECK(a.colours == b.colours);
}
