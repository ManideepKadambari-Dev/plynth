#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/steps/MeshCut.h"
#include "native/steps/Weathering.h"
#include "native/NativeWeld.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>

using namespace plynth;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// Full dirt 0.6 m high with streaks and edge wear.
nativeweather::Paint fullPaint()
{
    nativeweather::Paint paint;
    paint.look.amount = 1.0;
    paint.look.dirtHeight = 0.6;
    paint.look.seed = 3;
    paint.surfaceOf = {{"Brick", "Wall_Outside"}, {"Top", "Wall_Top"}, {"Paint", "Wall_Inside"}};
    return paint;
}

// A box whose level faces are in one slot and whose sides are in another.
NativeMesh wallBox(Vec3 low, Vec3 high, const std::string& side, const std::string& level)
{
    const NativeMesh box = test::boxMesh(low, high, side);
    nativekit::Soup soup;
    for (std::size_t k = 0; k + 2 < box.indices.size(); k += 3) {
        const Vec3 a = nativekit::toVec(box.positions[box.indices[k]]);
        const Vec3 b = nativekit::toVec(box.positions[box.indices[k + 1]]);
        const Vec3 c = nativekit::toVec(box.positions[box.indices[k + 2]]);
        soup.triangle(a, b, c, std::fabs(nativekit::triangleNormal(a, b, c).z) > 0.5 ? level : side);
    }
    return soup.take("walls");
}

// True when a mesh has a point at a height.
bool hasHeight(const NativeMesh& mesh, float z)
{
    for (const Float3& p : mesh.positions) {
        if (std::fabs(p.z - z) < 1e-4f) return true;
    }
    return false;
}

}

TEST_CASE("the noise, dirt and streak rules give the numbers they always gave", "[core][native][weathering]")
{
    using namespace nativeweather;
    CHECK(noise(1.0, -0.1, 0.05, 3) == Approx(0.4115996104847362));
    CHECK(noise(-2.3, 4.7, 1.1, 7) == Approx(0.556574828587452));
    CHECK(noise(2.0, -0.1, 0.0, 3, 0.175) == Approx(0.4224383011745918));
    CHECK(dirt(0.2, 0.0, 0.6, 0.8, 0.5) == Approx(0.4354648431614539));
    CHECK(dirt(0.6, 0.0, 0.6, 1.0, 1.0) == 0.0);
    CHECK(dirt(0.1, 0.0, 0.0, 1.0, 1.0) == 0.0);
    CHECK(streak(0.1, -0.3, 0.5, 0.9, 1.0, 0.5) == Approx(0.45));
    CHECK(streak(0.6, -0.3, 0.5, 0.9, 1.0, 0.5) == 0.0);
    CHECK(streak(0.1, -1.0, 0.5, 0.9, 1.0, 0.5) == 0.0);
    CHECK(weathers("Wall_Outside"));
    CHECK(weathers("Roof"));
    CHECK_FALSE(weathers("Wall_Inside"));
    CHECK_FALSE(weathers("Frame"));
}

TEST_CASE("a wall gets dirt at its foot and wear on its corners and keeps its shape", "[core][native][weathering]")
{
    const nativeweather::Paint paint = fullPaint();
    NativeMesh mesh = wallBox({0, 0, 0}, {4, 5, 3}, "Brick", "Top");
    nativeweather::ObjectRules rules;
    rules.wallTops = true;
    REQUIRE(nativeweather::paintMesh(mesh, paint, rules));
    REQUIRE(mesh.weathering.size() == mesh.positions.size());
    REQUIRE(mesh.normals.size() == mesh.positions.size());
    CHECK(test::meshIsClosed(mesh));
    CHECK(test::meshVolume(mesh) == Approx(60.0).margin(1e-3));
    // The fade needs lines at a third of the dirt height and at the height.
    CHECK(hasHeight(mesh, 0.2f));
    CHECK(hasHeight(mesh, 0.6f));
    // The wall top covers the upper edges, so no band runs along them.
    CHECK_FALSE(hasHeight(mesh, 2.94f));

    bool band = false;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const std::uint32_t v = mesh.indices[i];
        const Float3 p = mesh.positions[v];
        const Float4 c = mesh.weathering[v];
        CHECK(c.w == 1.0f);
        if (std::fabs(mesh.normals[v].z) > 0.5f) {
            CHECK(c.x == 0.0f);
            continue;
        }
        CHECK(c.x == Approx(nativeweather::dirt(p.z, 0.0, 0.6, 1.0, nativeweather::noise(p.x, p.y, p.z, 3))).margin(1e-4));
        if (p.z > 0.59f) CHECK(c.x < 1e-4f);
        const float x = std::min(p.x, 4.0f - p.x);
        const float y = std::min(p.y, 5.0f - p.y);
        const bool corner = x < 1e-4f && y < 1e-4f;
        CHECK((c.z > 0.3f) == corner);
        if (!corner) CHECK(c.z == 0.0f);
        band = band || std::fabs(std::max(x, y) - 0.06f) < 1e-4f;
    }
    CHECK(band);
}

TEST_CASE("a mesh with no outside surface is left as it was", "[core][native][weathering]")
{
    NativeMesh mesh = wallBox({0, 0, 0}, {4, 5, 3}, "Paint", "Unknown");
    const NativeMesh before = mesh;
    CHECK_FALSE(nativeweather::paintMesh(mesh, fullPaint()));
    CHECK(mesh == before);
}

TEST_CASE("streaks run down from the sill of a window and stay under it", "[core][native][weathering]")
{
    nativeweather::Paint paint = fullPaint();
    paint.look.edgeWear = false;
    nativeweather::StreakOpening window;
    window.centre = {2.0, 0.1};
    window.tangent = {1.0, 0.0};
    window.right = {0.0, -1.0};
    window.halfWidth = 0.5;
    window.halfThickness = 0.1;
    window.bottom = 2.0;
    paint.openings = {window};
    // The face at y 0 with a window from x 1.5 to 2.5 that starts at 2 m.
    nativekit::Soup soup;
    const auto part = [&](double x0, double x1, double z0, double z1) { soup.quad({x0, 0, z0}, {x1, 0, z0}, {x1, 0, z1}, {x0, 0, z1}, "Brick"); };
    part(0.0, 1.5, 0.0, 3.0);
    part(2.5, 4.0, 0.0, 3.0);
    part(1.5, 2.5, 0.0, 2.0);
    NativeMesh mesh = soup.take("face");
    REQUIRE(nativeweather::paintMesh(mesh, paint));
    CHECK(hasHeight(mesh, 1.1f)); // where the 0.9 m of streaks end
    float most = 0.0f;
    std::set<int> across;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        const float green = mesh.weathering[i].y;
        if (p.x < 1.4f || p.x > 2.6f || p.z < 1.09f) CHECK(green == 0.0f);
        if (std::fabs(p.z - 2.0f) < 1e-4f) {
            CHECK(green >= 0.35f);
            across.insert(static_cast<int>(std::lround(p.x * 100.0f)));
        }
        most = std::max(most, green);
    }
    CHECK(across == std::set<int>{150, 175, 200, 225, 250});
    CHECK(most <= 1.0f);
}

TEST_CASE("only windows and plain openings with a sill get streaks", "[core][native][weathering]")
{
    BuildPlan plan = test::openingPlan();
    plan.floors[0].elevation = 3.0;
    OpeningBuild window = plan.floors[0].openings[0];
    window.type = OpeningType::Window;
    window.sill = 0.9;
    OpeningBuild ruined = window;
    ruined.ruined = true;
    plan.floors[0].openings.push_back(window);
    plan.floors[0].openings.push_back(ruined);
    const auto found = nativeweather::streakOpenings(plan);
    REQUIRE(found.size() == 1);
    CHECK(found[0].bottom == Approx(3.9));
    CHECK(found[0].halfWidth == Approx(0.5));
}

TEST_CASE("the weathering step paints what the look asks for and nothing without it", "[core][native][weathering]")
{
    BuildPlan plan = test::openingPlan();
    plan.floors[0].openings.clear();
    plan.materialSlots = {{"Brick", "brick", "Wall_Outside"}, {"Paint", "", "Wall_Inside"}};
    Project project = makeNewProject();
    NativeBuildInput input;
    input.plan = &plan;
    input.project = &project;
    const auto build = [&] {
        NativeBuildContext context;
        context.input = &input;
        for (const char* slot : {"Brick", "Paint"}) {
            NativeWorkObject object;
            object.object = slot;
            object.kind = "walls";
            object.floor = "f1";
            object.mesh = test::boxMesh({0, 0, 0}, {4, 5, 3}, slot);
            context.objects.push_back(std::move(object));
        }
        test::requireOk(test::runStep("weathering", context));
        return context.objects;
    };
    for (const NativeWorkObject& object : build()) CHECK(object.mesh.weathering.empty());
    project.settings.look.weathering = Weathering{};
    const std::vector<NativeWorkObject> painted = build();
    CHECK(painted[0].mesh.weathering.size() == painted[0].mesh.positions.size());
    CHECK(painted[1].mesh.weathering.empty());
    // The same seed paints the same mesh.
    CHECK(build()[0].mesh == painted[0].mesh);
}

TEST_CASE("welding, picking and joining keep the painted weathering", "[core][native][weathering]")
{
    NativeMesh mesh = test::cubeMesh("SM_Cube", 1.0f);
    // Two points at one place that differ only in their paint stay two.
    mesh.positions.push_back(mesh.positions[0]);
    mesh.normals.push_back(mesh.normals[0]);
    mesh.uvs[0].push_back(mesh.uvs[0][0]);
    mesh.weathering.assign(9, Float4{0.0f, 0.0f, 0.0f, 1.0f});
    mesh.weathering[8] = {0.5f, 0.25f, 0.125f, 1.0f};
    mesh.indices[0] = 8;
    NativeMesh welded = mesh;
    nativeweld::weldVertices(welded);
    CHECK(welded.positions.size() == 9);
    CHECK(welded.weathering == mesh.weathering);

    std::vector<char> chosen(12, 0);
    chosen[0] = 1;
    const NativeMesh picked = nativecut::pickTriangles(mesh, chosen);
    REQUIRE(picked.weathering.size() == 3);
    CHECK(picked.weathering[0] == mesh.weathering[8]);

    nativecut::MeshJoin join;
    join.add(test::cubeMesh("SM_Clean", 1.0f), kNativeIdentity);
    join.add(mesh, kNativeIdentity, chosen);
    const NativeMesh joined = join.finish("both");
    REQUIRE(joined.weathering.size() == joined.positions.size());
    CHECK(joined.weathering.front() == Float4{0.0f, 0.0f, 0.0f, 1.0f});
    CHECK(std::count(joined.weathering.begin(), joined.weathering.end(), mesh.weathering[8]) == 1);
}

TEST_CASE("the colour layers go into a GLB under names no viewer tints with and come back the same", "[core][native][weathering][glb]")
{
    NativeScene scene;
    scene.building = "Layers";
    NativeMesh mesh = test::cubeMesh("SM_Cube");
    mesh.colours.assign(8, Float4{0.75f, 0.5f, 1.0f, 1.0f});
    mesh.weathering.assign(8, Float4{0.5f, 0.0f, 0.25f, 1.0f});
    mesh.weathering[3] = {0.125f, 1.0f, 0.0f, 1.0f};
    setMeshHash(mesh);
    NativeInstance instance;
    instance.mesh = addSceneMesh(scene, mesh);
    instance.object = "cube";
    scene.instances.push_back(instance);
    const GlbBytes bytes = writeGlbToMemory(scene);
    test::requireOk(bytes.status);
    const nlohmann::json json = test::glbJson(bytes.bytes);
    for (const auto& primitive : json["meshes"][0]["primitives"]) {
        CHECK_FALSE(primitive["attributes"].contains("COLOR_0"));
        CHECK(primitive["attributes"].contains("_PLYNTH_SHAPE"));
        CHECK(primitive["attributes"].contains("_PLYNTH_WEATHERING"));
    }
    const GlbRead read = readGlbFromMemory(bytes.bytes, {});
    test::requireOk(read.status);
    CHECK(read.scene.meshes[0].colours == mesh.colours);
    CHECK(read.scene.meshes[0].weathering == mesh.weathering);
    CHECK(read.scene.meshes[0].hash == mesh.hash);
    NativeMesh bare = mesh;
    bare.weathering.clear();
    CHECK(meshContentHash(bare) != mesh.hash);
}

TEST_CASE("with weathering a link never sends the baked wear alone, which its materials would take for paint", "[core][native][weathering][export]")
{
    for (const bool weathered : {false, true}) {
        CAPTURE(weathered);
        test::TempDir dir("weather-link");
        NativeScene scene = test::sampleScene(dir.path());
        for (NativeInstance& instance : scene.instances) instance.library.reset();
        fs::create_directories(buildFolder(dir.path()));
        test::requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
        ExportRequest request;
        request.projectFolder = dir.path();
        request.project = makeNewProject();
        request.project.settings.name = "Sample";
        if (weathered) request.project.settings.look.weathering = Weathering{};
        request.settings.profile = ExportProfile::Unreal;
        request.settings.shaping.bakeWear = true;
        request.settings.force = true;
        request.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
        const ExportReport report = runExport(request);
        test::requireOk(report.status);
        std::ifstream in(report.linkBundleFile, std::ios::binary);
        const nlohmann::json bundle = nlohmann::json::parse(in);
        int withColour = 0;
        for (const nlohmann::json& mesh : bundle.at("meshes")) {
            bool colour = false;
            bool shape = false;
            for (const nlohmann::json& s : mesh.at("streams")) {
                colour = colour || s.at("name") == "colour";
                shape = shape || s.at("name") == "shape";
            }
            if (!colour) continue; // the far version has its own material
            ++withColour;
            CHECK(shape == weathered);
        }
        CHECK(withColour >= 2);
    }
}

TEST_CASE("the mesh file of a link gives the engine one colour stream, the weathering first", "[core][native][weathering][glb]")
{
    test::TempDir dir("weather-streams");
    const auto streams = [&](const NativeMesh& mesh) {
        const fs::path file = dir.path() / "mesh.glb";
        const GlbMeshFile written = writeMeshGlb(mesh, file);
        test::requireOk(written.status);
        std::ifstream in(file, std::ios::binary);
        const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::map<std::string, std::vector<float>> out;
        for (const GlbStream& s : written.streams) {
            if (s.name != "colour" && s.name != "shape") continue;
            CHECK(s.type == "f32x4");
            CHECK(s.count == mesh.positions.size());
            std::vector<float> values(s.length / 4);
            std::memcpy(values.data(), bytes.data() + s.offset, s.length);
            out[s.name] = values;
        }
        return out;
    };
    NativeMesh mesh = test::cubeMesh("SM_Cube");
    CHECK(streams(mesh).empty());
    mesh.colours.assign(8, Float4{0.75f, 0.5f, 1.0f, 1.0f});
    auto found = streams(mesh);
    REQUIRE(found.size() == 1);
    // Alpha 0 marks a painted point; a mesh without colours is white with alpha 1 in the engine.
    CHECK(std::vector<float>(found["colour"].begin(), found["colour"].begin() + 4) == std::vector<float>{0.75f, 0.5f, 1.0f, 0.0f});
    mesh.weathering.assign(8, Float4{0.5f, 0.0f, 0.25f, 1.0f});
    found = streams(mesh);
    REQUIRE(found.size() == 2);
    CHECK(std::vector<float>(found["colour"].begin(), found["colour"].begin() + 4) == std::vector<float>{0.5f, 0.0f, 0.25f, 0.0f});
    CHECK(std::vector<float>(found["shape"].begin(), found["shape"].begin() + 4) == std::vector<float>{0.75f, 0.5f, 1.0f, 0.0f});
}
