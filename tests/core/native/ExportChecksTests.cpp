#include "../SchemaSupport.h"
#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/CheckShapes.h"
#include "native/ExportChecks.h"
#include "native/ExportGroupOf.h"
#include "native/ReplacedFiles.h"
#include "native/ReportFacts.h"
#include "native/steps/ExportState.h"
#include "native/steps/LightmapUvs.h"

#include <thread>
#include <atomic>
#include <plynth/core/Project.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/native/NativeChecks.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

QualityCheckResult resultOf(const std::vector<QualityCheckResult>& results, const std::string& id)
{
    const auto found = std::find_if(results.begin(), results.end(), [&](const QualityCheckResult& c) { return c.id == id; });
    REQUIRE(found != results.end());
    return *found;
}

// A mesh of triangles in the UV square, each given by its three corners.
NativeMesh uvTriangles(const std::vector<Float2>& corners)
{
    NativeMesh mesh;
    mesh.uvs.resize(1);
    for (const Float2& corner : corners) {
        mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
        mesh.positions.push_back(Float3{corner.x, corner.y, 0.0f});
        mesh.uvs[0].push_back(corner);
    }
    return mesh;
}

// The corners of a box that starts at the origin.
std::vector<Float3> boxPoints(float x, float y, float z)
{
    std::vector<Float3> points;
    for (const float pz : {0.0f, z}) {
        for (const float py : {0.0f, y}) {
            for (const float px : {0.0f, x}) points.push_back(Float3{px, py, pz});
        }
    }
    return points;
}

// Adds a prop: a box as wide as side, half as deep and a quarter as high, moved along x, scaled and turned about z.
void addProp(NativeScene& scene, const std::string& id, float side, double x, double scale = 1.0, double turn = 0.0)
{
    NativeMesh mesh = boxMesh(Vec3{0, 0, 0}, Vec3{side, side / 2.0, side / 4.0}, "wood");
    mesh.name = "SM_" + id + "_" + std::to_string(scene.meshes.size());
    setMeshHash(mesh);
    NativeInstance instance;
    instance.mesh = scene.meshes.size();
    instance.kind = "item";
    instance.id = id;
    instance.object = id;
    instance.group = "props";
    const double c = std::cos(turn) * scale;
    const double s = std::sin(turn) * scale;
    instance.transform = {c, s, 0, 0, -s, c, 0, 0, 0, 0, scale, 0, x, 0, 0, 1};
    scene.meshes.push_back(std::move(mesh));
    scene.instances.push_back(std::move(instance));
}

void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

}

TEST_CASE("UVs overlap only when two triangles cover the same spot", "[core][native][checks]")
{
    // Two halves of a square share an edge.
    CHECK_FALSE(uvsOverlap(uvTriangles({Float2{0, 0}, Float2{1, 0}, Float2{1, 1}, Float2{0, 0}, Float2{1, 1}, Float2{0, 1}})));
    // The second triangle lies on the first.
    CHECK(uvsOverlap(uvTriangles({Float2{0, 0}, Float2{1, 0}, Float2{1, 1}, Float2{0.5f, 0}, Float2{1, 0}, Float2{1, 0.5f}})));
    // Nothing outside the square is baked, so nothing there counts.
    CHECK_FALSE(uvsOverlap(uvTriangles({Float2{2, 2}, Float2{3, 2}, Float2{3, 3}, Float2{2, 2}, Float2{3, 2}, Float2{3, 3}})));
}

TEST_CASE("a collision piece whose points lie in one plane is flat", "[core][native][checks]")
{
    CHECK_FALSE(hullIsFlat(boxPoints(1.0f, 1.0f, 1.0f)));
    CHECK_FALSE(hullIsFlat(boxPoints(4.0f, 4.0f, 0.001f)));
    CHECK(hullIsFlat(boxPoints(1.0f, 1.0f, 0.0f)));
    CHECK(hullIsFlat({Float3{0, 0, 0}, Float3{1, 0, 0}, Float3{0, 1, 0}}));
    CHECK(hullIsFlat({Float3{0, 0, 0}, Float3{1, 1, 1}, Float3{2, 2, 2}, Float3{3, 3, 3}}));
}

TEST_CASE("the scene checks name overlapping furniture, flat collision and slots without a material", "[core][native][checks]")
{
    NativeScene scene;
    scene.building = "House";
    NativeMaterial wood;
    wood.key = "wood";
    wood.slot = "wood";
    scene.materials = {wood};
    addProp(scene, "chair", 0.5f, 0.0);
    // Every triangle shows the same half of the square.
    NativeMesh& chair = scene.meshes[0];
    const Float2 corners[3] = {Float2{0, 0}, Float2{1, 0}, Float2{1, 1}};
    chair.uvs = {std::vector<Float2>(chair.positions.size())};
    for (std::size_t i = 0; i < chair.indices.size(); ++i) chair.uvs[0][chair.indices[i]] = corners[i % 3];
    chair.collision = AssemblyCollision::Convex;
    chair.hulls = {boxPoints(0.5f, 0.25f, 0.125f)};
    const QualityCheckResult uvs = resultOf(runNativeQualityChecks(scene), "uvs");
    CHECK(uvs.status == QualityStatus::Warning);
    REQUIRE(uvs.findings.size() == 1);
    CHECK(uvs.findings[0].message == "chair has UVs that overlap, so a baked map would share space.");
    CHECK(resultOf(runNativeQualityChecks(scene), "collision").status == QualityStatus::Pass);
    CHECK(resultOf(runNativeQualityChecks(scene), "materials").status == QualityStatus::Pass);

    chair.hulls = {boxPoints(0.5f, 0.25f, 0.0f)};
    CHECK(resultOf(runNativeQualityChecks(scene), "collision").status == QualityStatus::Fail);

    scene.materials[0].surface = "Floor";
    const QualityCheckResult neutral = resultOf(runNativeQualityChecks(scene), "materials");
    CHECK(neutral.status == QualityStatus::Warning);
    REQUIRE(neutral.findings.size() == 1);
    CHECK(neutral.findings[0].message == "The slot wood has no material, so it shows the neutral Floor look on chair. Pick a material for wood.");
    // A light strip glows on purpose, and a library material is a choice.
    scene.materials[0].surface = "Light_Strip";
    CHECK(resultOf(runNativeQualityChecks(scene), "materials").status == QualityStatus::Pass);
    scene.materials[0].surface = "Floor";
    scene.materials[0].library = "oak_planks";
    CHECK(resultOf(runNativeQualityChecks(scene), "materials").status == QualityStatus::Pass);
}

TEST_CASE("the walls of a shell may reach less far than the plan but never past it", "[core][native][checks][shellonly]")
{
    NativeScene scene;
    addProp(scene, "w1", 2.0f, 0.0); // 2 by 1 by 0.5 m
    scene.instances[0].kind = "walls";
    NativeCheckParams params;
    params.wallsMin = std::array<double, 3>{0.0, 0.0, 0.0};
    params.wallsMax = std::array<double, 3>{4.0, 1.0, 0.5};
    const auto scale = [&] { return resultOf(runNativeQualityChecks(scene, params), "scale").status; };
    CHECK(scale() == QualityStatus::Fail);
    params.wallsLeftOut = true;
    CHECK(scale() == QualityStatus::Pass);
    params.wallsMax = std::array<double, 3>{1.0, 1.0, 0.5};
    CHECK(scale() == QualityStatus::Fail);
    params.wallsLeftOut = false;
    CHECK(scale() == QualityStatus::Fail);
}

TEST_CASE("the groups check of a plain export finds an object no file takes and a file with no object", "[core][native][checks]")
{
    NativeScene scene;
    addProp(scene, "chair", 0.5f, 0.0);
    addProp(scene, "lamp", 0.5f, 2.0);
    scene.instances[1].kind = "wall_lamp";
    ExportGroup walls;
    walls.id = "structure";
    walls.kinds = {"walls"};
    ExportGroup furniture;
    furniture.id = "furniture";
    furniture.kinds = {"item"};
    std::vector<ExportGroup> groups{walls, furniture};
    CHECK(exportGroupOf(groups, scene.instances[0]) == 1);
    CHECK(exportGroupOf(groups, scene.instances[1]) == -1);

    NativeCheckParams params;
    params.profile = ExportProfile::Plain;
    params.groups = &groups;
    const QualityCheckResult lost = resultOf(runNativeQualityChecks(scene, params), "groups");
    CHECK(lost.status == QualityStatus::Fail);
    REQUIRE(lost.findings.size() == 1);
    CHECK(lost.findings[0].message == "lamp is in no group, so no file would hold it.");

    groups[1].rest = true;
    const QualityCheckResult empty = resultOf(runNativeQualityChecks(scene, params), "groups");
    CHECK(empty.status == QualityStatus::Warning);
    REQUIRE(empty.findings.size() == 1);
    CHECK(empty.findings[0].message == "The group structure gets no object, so its file is not written.");
    groups.erase(groups.begin());
    CHECK(resultOf(runNativeQualityChecks(scene, params), "groups").status == QualityStatus::Pass);
}

TEST_CASE("a written GLB is read back against the scene", "[core][native][checks]")
{
    using Files = std::map<std::string, std::vector<std::size_t>>;
    TempDir dir("written-check");
    NativeScene scene = sampleScene(dir.path());
    const fs::path file = dir.path() / "All.glb";
    GlbWriteOptions options;
    options.extras = false;
    options.embedTextures = false;
    requireOk(writeGlb(scene, file, options));
    Files files;
    files["All.glb"] = {0, 1, 2};
    const QualityCheckResult right = writtenFilesCheck(scene, dir.path(), files);
    INFO((right.findings.empty() ? right.message : right.findings[0].message));
    CHECK(right.status == QualityStatus::Pass);
    CHECK(right.phase == QualityPhase::File);

    // An object too many, then one that stands a centimetre away.
    Files fewer;
    fewer["All.glb"] = {0, 1};
    CHECK(writtenFilesCheck(scene, dir.path(), fewer).findings.at(0).message == "All.glb holds 3 objects, 2 were written.");
    scene.instances[1].transform[12] += 0.01;
    const QualityCheckResult moved = writtenFilesCheck(scene, dir.path(), files);
    CHECK(moved.status == QualityStatus::Fail);
    REQUIRE(moved.findings.size() == 1);
    CHECK(moved.findings[0].planId == "w2");

    // A file cut short, and one that is gone.
    fs::resize_file(file, fs::file_size(file) - 4);
    CHECK(writtenFilesCheck(scene, dir.path(), files).findings.at(0).message == "All.glb could not be read back: it is cut short.");
    fs::remove(file);
    CHECK(writtenFilesCheck(scene, dir.path(), files).findings.at(0).message == "All.glb could not be read back: the file is missing.");
}

TEST_CASE("the part collision check compares the pieces with their part", "[core][native][checks]")
{
    NativeScene scene;
    CHECK(partCollisionCheck(scene).status == QualityStatus::Skipped);
    addProp(scene, "bench", 2.0f, 0.0);
    scene.meshes[0].collision = AssemblyCollision::Ucx;
    scene.meshes[0].hulls = {boxPoints(2.0f, 1.0f, 0.5f)};
    CHECK(partCollisionCheck(scene).status == QualityStatus::Pass);
    // Past the part by 0.1 m, then over 30 percent of it.
    scene.meshes[0].hulls = {boxPoints(2.1f, 1.0f, 0.5f)};
    CHECK(partCollisionCheck(scene).status == QualityStatus::Warning);
    scene.meshes[0].hulls = {boxPoints(0.6f, 1.0f, 0.5f)};
    CHECK(partCollisionCheck(scene).status == QualityStatus::Warning);
}

TEST_CASE("replaced files come back whole, also inside a folder that was added to", "[core][native][export][atomic]")
{
    TempDir dir("replaced");
    const fs::path out = dir.path() / "out";
    const fs::path fresh = dir.path() / "new";
    writeText(out / "a.json", "old a");
    writeText(out / "Textures" / "same.png", "old same");
    writeText(out / "Textures" / "other.png", "old other");
    const auto stage = [&] {
        writeText(fresh / "a.json", "new a");
        writeText(fresh / "Textures" / "same.png", "new same");
        writeText(fresh / "Textures" / "added.png", "new added");
    };
    stage();
    {
        ReplacedFiles files(out / ".aside");
        CHECK(files.take(out / "nothing.txt"));
        CHECK(files.place(fresh / "a.json", out / "a.json"));
        CHECK(files.place(fresh / "Textures", out / "Textures"));
        CHECK(readTextFile(out / "Textures" / "same.png") == "new same");
        CHECK(readTextFile(out / "Textures" / "other.png") == "old other");
    }
    // It was never told that the export stands, so everything is as it was.
    CHECK(readTextFile(out / "a.json") == "old a");
    CHECK(readTextFile(out / "Textures" / "same.png") == "old same");
    CHECK(readTextFile(out / "Textures" / "other.png") == "old other");
    CHECK_FALSE(fs::exists(out / "Textures" / "added.png"));
    CHECK_FALSE(fs::exists(out / ".aside"));

    stage();
    ReplacedFiles files(out / ".aside");
    CHECK(files.place(fresh / "a.json", out / "a.json"));
    CHECK(files.place(fresh / "Textures", out / "Textures"));
    files.discard();
    files.restore();
    CHECK(readTextFile(out / "a.json") == "new a");
    CHECK(readTextFile(out / "Textures" / "added.png") == "new added");
    CHECK_FALSE(fs::exists(out / ".aside"));
}

TEST_CASE("a lightmap UV map lies in the square with no overlap and keeps the mesh as it was", "[core][native][lightmap]")
{
    NativeMesh mesh = cubeMesh("SM_Cube", 2.0f);
    // Another amount of dirt on every point, so a point that lost its paint or took another's shows.
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) mesh.weathering.push_back(Float4{static_cast<float>(i) / 8.0f, 0.0f, 0.0f, 1.0f});
    const NativeMesh before = mesh;
    REQUIRE(nativekit::addLightmapUvs(mesh));
    REQUIRE(mesh.weathering.size() == mesh.positions.size());
    REQUIRE(mesh.uvs.size() == 2);
    REQUIRE(mesh.positions.size() >= 8);
    CHECK(mesh.normals.size() == mesh.positions.size());
    CHECK(mesh.uvs[0].size() == mesh.positions.size());
    REQUIRE(mesh.uvs[1].size() == mesh.positions.size());
    for (const Float2& uv : mesh.uvs[1]) {
        CHECK(uv.x >= 0.0f);
        CHECK(uv.x <= 1.0f);
        CHECK(uv.y >= 0.0f);
        CHECK(uv.y <= 1.0f);
    }
    // The mesh's own points keep their numbers, and every corner is where it was.
    for (std::size_t i = 0; i < 8; ++i) CHECK(mesh.positions[i] == before.positions[i]);
    REQUIRE(mesh.indices.size() == before.indices.size());
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        CHECK(mesh.positions[mesh.indices[i]] == before.positions[before.indices[i]]);
        CHECK(mesh.uvs[0][mesh.indices[i]] == before.uvs[0][before.indices[i]]);
        CHECK(mesh.weathering[mesh.indices[i]] == before.weathering[before.indices[i]]);
    }
    CHECK(mesh.submeshes == before.submeshes);
    NativeMesh baked = mesh;
    baked.uvs = {mesh.uvs[1]};
    CHECK_FALSE(uvsOverlap(baked));
}

TEST_CASE("a dense model keeps its own UV pieces for baked light and no two faces share a spot", "[core][native][lightmap]") {
    // A sheet of 80,000 triangles rolled up twice, with the same UVs on both turns, the last strip without any UVs.
    constexpr int kAcross = 400;
    constexpr int kAlong = 100;
    // As big as a chair and as small as a ring, whose faces are thousandths of a square millimetre.
    const float size = GENERATE(1.0f, 0.01f);
    NativeMesh mesh;
    mesh.uvs.emplace_back();
    for (int i = 0; i <= kAcross; ++i) {
        for (int j = 0; j <= kAlong; ++j) {
            const double turn = 4.0 * 3.14159265 * i / kAcross;
            const double r = 1.0 + 0.5 * i / kAcross;
            mesh.positions.push_back({static_cast<float>(r * std::cos(turn)), static_cast<float>(r * std::sin(turn)), 2.0f * j / kAlong});
            const float along = static_cast<float>(j) / kAlong;
            // The UVs go forth and back in a circle, so the second turn lies on the first.
            mesh.uvs[0].push_back(j >= kAlong - 1 ? Float2{0.5f, 0.5f}
                                                  : Float2{static_cast<float>(0.5 + (0.2 + 0.3 * along) * std::cos(turn)), static_cast<float>(0.5 + (0.2 + 0.3 * along) * std::sin(turn))});
        }
    }
    for (std::uint32_t i = 0; i < kAcross; ++i) {
        for (std::uint32_t j = 0; j < kAlong; ++j) {
            const std::uint32_t k = i * (kAlong + 1) + j;
            for (const std::uint32_t v : {k, k + kAlong + 1, k + 1, k + 1, k + kAlong + 1, k + kAlong + 2}) mesh.indices.push_back(v);
        }
    }
    for (Float3& p : mesh.positions) p = {p.x * size, p.y * size, p.z * size};
    REQUIRE(mesh.indices.size() / 3 >= 50000);
    const std::vector<Float3> before = mesh.positions;
    const std::vector<std::uint32_t> faces = mesh.indices;
    const auto layout = nativekit::makeLightmapLayout(mesh);
    REQUIRE(layout.has_value());
    CHECK(*nativekit::makeLightmapLayout(mesh)->uv.data() == *layout->uv.data());
    REQUIRE(nativekit::applyLightmapLayout(mesh, *layout));
    std::size_t moved = 0;
    for (std::size_t i = 0; i < faces.size(); ++i) moved += mesh.positions[mesh.indices[i]] == before[faces[i]] ? 0 : 1;
    CHECK(moved == 0);
    // Every texel of a fine picture has one face, and faces get a share of it that fits their size.
    constexpr int kSide = 1024;
    std::vector<unsigned char> used(static_cast<std::size_t>(kSide) * kSide, 0);
    std::size_t covered = 0;
    std::size_t shared = 0;
    std::size_t outside = 0;
    double least = 1e30;
    double most = 0.0;
    const std::vector<Float2>& uv = mesh.uvs[1];
    for (std::size_t t = 0; t < faces.size(); t += 3) {
        const Float2 a = uv[mesh.indices[t]];
        const Float2 b = uv[mesh.indices[t + 1]];
        const Float2 c = uv[mesh.indices[t + 2]];
        for (const Float2& q : {a, b, c}) outside += q.x < 0 || q.x > 1 || q.y < 0 || q.y > 1 ? 1 : 0;
        const double det = (double(b.y) - c.y) * (double(a.x) - c.x) + (double(c.x) - b.x) * (double(a.y) - c.y);
        const Float3 pa = mesh.positions[mesh.indices[t]];
        const Float3 pb = mesh.positions[mesh.indices[t + 1]];
        const Float3 pc = mesh.positions[mesh.indices[t + 2]];
        const double x1 = pb.x - pa.x, y1 = pb.y - pa.y, z1 = pb.z - pa.z, x2 = pc.x - pa.x, y2 = pc.y - pa.y, z2 = pc.z - pa.z;
        const double surface = std::sqrt(std::pow(y1 * z2 - z1 * y2, 2) + std::pow(z1 * x2 - x1 * z2, 2) + std::pow(x1 * y2 - y1 * x2, 2));
        least = std::min(least, std::abs(det) / surface);
        most = std::max(most, std::abs(det) / surface);
        if (std::abs(det) < 1e-14) continue;
        const auto low = [](float p, float q, float r) { return std::max(0, static_cast<int>(std::floor(std::min({p, q, r}) * kSide - 0.5))); };
        const auto high = [](float p, float q, float r) { return std::min(kSide - 1, static_cast<int>(std::ceil(std::max({p, q, r}) * kSide))); };
        for (int y = low(a.y, b.y, c.y); y <= high(a.y, b.y, c.y); ++y) {
            for (int x = low(a.x, b.x, c.x); x <= high(a.x, b.x, c.x); ++x) {
                const double px = (x + 0.5) / kSide;
                const double py = (y + 0.5) / kSide;
                const double w1 = ((double(b.y) - c.y) * (px - c.x) + (double(c.x) - b.x) * (py - c.y)) / det;
                const double w2 = ((double(c.y) - a.y) * (px - c.x) + (double(a.x) - c.x) * (py - c.y)) / det;
                if (w1 <= 1e-6 || w2 <= 1e-6 || w1 + w2 >= 1.0 - 1e-6) continue;
                unsigned char& texel = used[static_cast<std::size_t>(y) * kSide + static_cast<std::size_t>(x)];
                ++covered;
                shared += texel ? 1 : 0;
                texel = 1;
            }
        }
    }
    CHECK(outside == 0);
    INFO(covered << " covered, " << shared << " shared");
    CHECK(shared == 0);
    CHECK(covered > used.size() / 4);
    INFO("the share of the picture for its size goes from " << least << " to " << most);
    CHECK(least > 0.0);
    CHECK(most < least * 40.0);
}

TEST_CASE("many lightmap unwraps at the same time all come to an end", "[core][native][lightmap]") {
    NativeMesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    mesh.indices = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    std::atomic<int> made{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 8; ++t) {
        pool.emplace_back([&] {
            for (int i = 0; i < 250; ++i) made += nativekit::makeLightmapLayout(mesh) ? 1 : 0;
        });
    }
    for (std::thread& t : pool) t.join();
    CHECK(made == 2000);
}

TEST_CASE("a kept unwrap fits only the mesh it was made for", "[core][native][lightmap]")
{
    TempDir dir("lightmap-kept");
    const NativeMesh mesh = cubeMesh("SM_Cube", 2.0f);
    const auto layout = nativekit::makeLightmapLayout(mesh);
    REQUIRE(layout.has_value());
    const fs::path file = dir.path() / "cube.uv";
    nativekit::writeLightmapLayout(file, *layout);
    const auto read = nativekit::readLightmapLayout(file);
    REQUIRE(read.has_value());
    NativeMesh made = mesh;
    NativeMesh again = mesh;
    REQUIRE(nativekit::applyLightmapLayout(made, *layout));
    REQUIRE(nativekit::applyLightmapLayout(again, *read));
    CHECK((made == again));

    NativeMesh other = mesh;
    std::swap(other.indices[0], other.indices[1]);
    const NativeMesh untouched = other;
    CHECK_FALSE(nativekit::applyLightmapLayout(other, *read));
    CHECK((other == untouched));
    fs::resize_file(file, fs::file_size(file) - 1);
    CHECK_FALSE(nativekit::readLightmapLayout(file).has_value());
}

TEST_CASE("a send makes no lightmap map for glass and library meshes, a plain export makes one for each", "[core][native][lightmap]")
{
    for (const bool link : {false, true}) {
        INFO(link);
        TempDir dir("lightmap-step");
        NativeBuildContext context;
        NativeScene& scene = context.scene;
        addProp(scene, "chair", 0.5f, 0.0);
        addProp(scene, "sofa", 0.6f, 2.0);
        addProp(scene, "pane", 0.7f, 4.0);
        for (NativeMesh& mesh : scene.meshes) mesh.uvs = {std::vector<Float2>(mesh.positions.size())};
        scene.instances[1].library = NativeLibrarySource{"sofa", "", ""};
        scene.meshes[2].translucent = true;
        nativeexport::State state;
        state.link = link;
        state.work = dir.path() / "export_work";
        const nativeexport::Scope scope(state);
        requireOk(runStep("lightmap_uvs", context, NativePhase::Export));
        requireOk(runStep("lightmap_uvs_late", context, NativePhase::Export));
        const std::size_t other = link ? 1 : 2;
        CHECK(scene.meshes[0].uvs.size() == 2);
        CHECK(scene.meshes[1].uvs.size() == other);
        CHECK(scene.meshes[2].uvs.size() == other);
        CHECK(placedMeshCount(scene, state.facts.lightmapped) == (link ? 1 : 3));
        CHECK(state.bundleSettings.lightmapUvs == link);
    }
}

TEST_CASE("props get the cull distance of their size class and are counted once each", "[core][native][cull]")
{
    Project project = makeNewProject();
    project.settings.budget.cull.enabled = true;
    NativeBuildInput input;
    input.project = &project;
    NativeBuildContext context;
    context.input = &input;
    NativeScene& scene = context.scene;
    addProp(scene, "cup", 0.1f, 0.0);                  // tiny, 10 m
    addProp(scene, "vase", 0.4f, 1.0, 1.0, 0.7853982); // small, also when turned by 45 degrees, 25 m
    addProp(scene, "stool", 0.4f, 2.0, 2.0);           // 0.8 m once scaled, so medium, 60 m
    addProp(scene, "table", 3.0f, 4.0);                // larger than every class
    addProp(scene, "set", 0.1f, 8.0);                  // two objects of one item, 1.1 m from end to end, 60 m
    addProp(scene, "set", 0.1f, 9.0);
    addProp(scene, "strip", 0.1f, 12.0);
    scene.instances[6].kind = "trim"; // no prop
    {
        nativeexport::State state;
        const nativeexport::Scope scope(state);
        requireOk(runStep("cull_distance", context, NativePhase::Export));
        CHECK(state.facts.culledProps == 4);
    }
    CHECK(scene.instances[0].maxDistance == 10.0);
    CHECK(scene.instances[1].maxDistance == 25.0);
    CHECK(scene.instances[2].maxDistance == 60.0);
    CHECK(scene.instances[3].maxDistance == 0.0);
    CHECK(scene.instances[4].maxDistance == 60.0);
    CHECK(scene.instances[5].maxDistance == 60.0);
    CHECK(scene.instances[6].maxDistance == 0.0);

    // A plain file, which leaves the rest of Plynth's notes out, still carries the distance.
    GlbWriteOptions options;
    options.extras = false;
    const GlbBytes written = writeGlbToMemory(scene, options);
    requireOk(written.status);
    const nlohmann::json nodes = glbJson(written.bytes).at("nodes");
    CHECK(nodes[0].at("extras").at("plynth_cull_distance") == 10.0);
    CHECK_FALSE(nodes[3].contains("extras"));

    project.settings.budget.cull.enabled = false;
    nativeexport::State off;
    const nativeexport::Scope scope(off);
    requireOk(runStep("cull_distance", context, NativePhase::Export));
    CHECK(off.facts.culledProps == 0);
}

TEST_CASE("the report counts collision shapes and names the parts without collision and the assets placed", "[core][native][report]")
{
    NativeScene scene;
    addProp(scene, "bench", 1.0f, 0.0);
    addProp(scene, "door", 1.0f, 2.0);
    addProp(scene, "chair", 1.0f, 4.0);
    addProp(scene, "wall", 1.0f, 6.0);
    scene.meshes[0].collision = AssemblyCollision::Ucx;
    scene.meshes[0].hulls = {boxPoints(1, 1, 1), boxPoints(1, 1, 1), boxPoints(1, 1, 1)};
    scene.instances[1].kind = "door";
    scene.meshes[2].collision = AssemblyCollision::Box;
    scene.instances[2].library = NativeLibrarySource{"oak_chair", "ab12cd", ""};
    scene.instances[2].materials = {"asset:oak_chair:library:red_fabric"};
    scene.instances[3].kind = "walls";
    scene.meshes[3].collision = AssemblyCollision::Box;
    NativeMaterial fabric;
    fabric.key = "asset:oak_chair:library:red_fabric";
    fabric.library = "red_fabric";
    scene.materials = {fabric};
    // Three hulls of the bench and the box of the wall. The library's chair is not the building's own.
    CHECK(collisionShapeCount(scene) == 4);
    CHECK(partsWithoutCollision(scene) == std::vector<std::string>{scene.meshes[1].name});

    BuildPlan plan;
    FloorBuild floor;
    ItemBuild item;
    item.id = "chair";
    item.asset = "oak_chair";
    item.hiddenParts = {"cushion"};
    floor.items = {item};
    plan.floors = {floor};
    const std::vector<ExportPartsAsset> assets = placedAssets(scene, &plan);
    REQUIRE(assets.size() == 1);
    CHECK(assets[0].asset == "oak_chair");
    CHECK(assets[0].variant == "ab12cd");
    CHECK(assets[0].hiddenParts == std::vector<std::string>{"cushion"});
    REQUIRE(assets[0].materials.size() == 1);
    CHECK(assets[0].materials.at("wood") == "red_fabric");
}
