#include "StepTestSupport.h"

#include "native/steps/ExportState.h"
#include "native/steps/FarBake.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Document.h>
#include <plynth/core/Export.h>
#include <plynth/core/Library.h>
#include <plynth/core/Settings.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/NativeFarBake.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <ufbx.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <map>

namespace plynth {

namespace {

namespace fs = std::filesystem;

// A folder for one test, empty at the start.
fs::path scratch(const std::string& name) {
    const fs::path folder = fs::temp_directory_path() / ("plynth_far_bake_" + name);
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder, ec);
    return folder;
}

NativeMaterial flat(const std::string& slot, float r, float g, float b) {
    NativeMaterial m;
    m.key = slot;
    m.slot = slot;
    m.baseColour = {r, g, b, 1.0f};
    return m;
}

// A building of one box 4 by 4 by 3 metres with red walls and a blue glass quad a little outside its +x side.
NativeScene boxWithWindow(const fs::path& texture = {}) {
    NativeScene scene;
    scene.building = "Test";
    NativeMesh box = test::boxMesh({0, 0, 0}, {4, 4, 3}, "Wall");
    setMeshHash(box);
    scene.meshes.push_back(box);
    nativekit::Soup soup;
    soup.quad({4.02, 1.0, 1.0}, {4.02, 3.0, 1.0}, {4.02, 3.0, 2.2}, {4.02, 1.0, 2.2}, "Glass");
    NativeMesh glass = soup.take("glass");
    setMeshHash(glass);
    scene.meshes.push_back(glass);
    NativeMaterial wall = flat("Wall", 0.8f, 0.1f, 0.1f);
    if (!texture.empty()) {
        wall.baseColour = {1.0f, 1.0f, 1.0f, 1.0f};
        LibraryTexture t;
        t.file = texture;
        t.role = "base_color";
        t.colourSpace = "srgb";
        wall.textures.push_back(t);
    }
    scene.materials.push_back(wall);
    scene.materials.push_back(flat("Glass", 0.1f, 0.2f, 0.9f));
    NativeInstance shell;
    shell.mesh = 0;
    shell.kind = "walls";
    scene.instances.push_back(shell);
    NativeInstance window;
    window.mesh = 1;
    window.kind = "window";
    scene.instances.push_back(window);
    return scene;
}

NativeExportShaping shapingOf(int size) {
    NativeExportShaping shaping;
    shaping.stem = "Test";
    shaping.farMesh = true;
    shaping.farBudget.enabled = true;
    shaping.farBudget.textureSize = size;
    shaping.farBudget.triangles = 1000;
    return shaping;
}

struct Pixel {
    int r, g, b;
};

Pixel at(const NativeFarImage& image, int x, int y) {
    const std::size_t i = 3 * (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.size) + static_cast<std::size_t>(x));
    return {image.rgb[i], image.rgb[i + 1], image.rgb[i + 2]};
}

bool near(Pixel p, int r, int g, int b, int slack = 2) {
    return std::abs(p.r - r) <= slack && std::abs(p.g - g) <= slack && std::abs(p.b - b) <= slack;
}

}

TEST_CASE("the glow rules give the values the Blender export gave") {
    using namespace nativefar;
    CHECK(cellHash(0, 0, 0) == Catch::Approx(0.40755462646484375).margin(1e-12));
    CHECK(cellHash(3, 1, 5) == Catch::Approx(0.9775428175926208).margin(1e-12));
    CHECK(cellHash(-2, 4, 63) == Catch::Approx(0.5592618584632874).margin(1e-12));
    CHECK(cellHash(10, -7, 32) == Catch::Approx(0.481894314289093).margin(1e-12));
    CHECK(sideOf({1, 0, 0}) == 0);
    CHECK(sideOf({0, -1, 0}) == 16);
    CHECK(sideOf({0, 0, 1}) == -1);
    CHECK(sideOf({-1, 0.01, 0}) == 32);
    CHECK(windowValue({4.02, 2.0, 1.5}, {1, 0, 0}) == Catch::Approx(0.40755462646484375).margin(1e-12));
    CHECK(windowValue({-3.5, 7.25, 4.0}, {0.6, 0.8, 0}) == Catch::Approx(0.19783800840377808).margin(1e-12));
    CHECK(windowValue({0, 0, 0}, {0, 0, 1}) < 0.0);
}

TEST_CASE("panes that stand together are one window and a roof pane is none") {
    using namespace nativefar;
    std::vector<Pane> panes(4);
    panes[0].points = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}};
    panes[1].points = {{1.1, 0, 0}, {2, 0, 0}, {2, 0, 1}};
    panes[2].points = {{10, 0, 0}, {11, 0, 0}, {11, 0, 1}};
    panes[3].points = {{0, 0, 3}, {1, 1, 3}, {1, 0, 3}};
    for (int i = 0; i < 3; ++i) panes[static_cast<std::size_t>(i)].normal = {0, -1, 0};
    panes[3].normal = {0, 0, 1};
    const std::vector<WindowMark> marks = windowMarks(panes, {5, 5, 0}, nullptr);
    REQUIRE(marks.size() == 4);
    CHECK(marks[0].window);
    CHECK(marks[0].value == Catch::Approx(0.8705934882164001).margin(1e-12));
    CHECK(marks[1].value == marks[0].value);
    CHECK(marks[2].value == Catch::Approx(0.07936906814575195).margin(1e-12));
    CHECK_FALSE(marks[3].window);
}

TEST_CASE("a window finds the room whose floor lies behind it") {
    using namespace nativefar;
    nativefar::Room low;
    low.id = "b";
    low.z = 0.0;
    low.triangles = {{{{0, 0}, {4, 0}, {4, 4}}}, {{{0, 0}, {4, 4}, {0, 4}}}};
    nativefar::Room other;
    other.id = "a";
    other.z = 0.0;
    other.triangles = {{{{10, 0}, {14, 0}, {14, 4}}}, {{{10, 0}, {14, 4}, {10, 4}}}};
    const RoomTable table = makeRoomTable({low, other});
    CHECK(roomIndex(table, {4.0, 2.0, 1.5}, {1, 0, 0}) == 2);
    CHECK(roomIndex(table, {10.0, 2.0, 1.5}, {-1, 0, 0}) == 1);
    CHECK(roomIndex(table, {4.0, 2.0, 9.0}, {1, 0, 0}) == 0);
    CHECK(roomIndex(table, {40.0, 2.0, 1.5}, {1, 0, 0}) == 0);
}

TEST_CASE("the far picture is the same every time it is made") {
    NativeScene first = boxWithWindow();
    NativeFarBake kept;
    makeNativeFarMesh(first, nullptr, shapingOf(256), &kept);
    REQUIRE(kept.done);
    for (int i = 0; i < 8; ++i) {
        NativeScene again = boxWithWindow();
        NativeFarBake bake;
        makeNativeFarMesh(again, nullptr, shapingOf(256), &bake);
        REQUIRE(bake.colour.rgb == kept.colour.rgb);
        REQUIRE(bake.glow.rgb == kept.glow.rgb);
    }
}

// A tower of 12 by 12 by 40 metres, turned, whose fronts are panes of glass with gaps between them, far more than a far
// version has triangles.
NativeScene paneTower(double turn) {
    NativeScene scene;
    scene.building = "Test";
    nativekit::Soup soup;
    const double side = 12.0;
    const double height = 40.0;
    const double c = std::cos(turn);
    const double s = std::sin(turn);
    const auto put = [&](double x, double y, double z) { return Vec3{x * c - y * s, x * s + y * c, z}; };
    for (int front = 0; front < 4; ++front) {
        // Along a front anticlockwise seen from above, so its panes look out.
        const auto at = [&](double u, double z) {
            switch (front) {
            case 0: return put(u, 0, z);
            case 1: return put(side, u, z);
            case 2: return put(side - u, side, z);
            default: return put(0, side - u, z);
            }
        };
        for (int column = 0; column < 12; ++column) {
            for (int row = 0; row < 40; ++row) {
                const double u = column + 0.05;
                const double z = row + 0.05;
                soup.quad(at(u, z), at(u + 0.9, z), at(u + 0.9, z + 0.9), at(u, z + 0.9), "Glass");
            }
        }
    }
    soup.quad(put(0, 0, height), put(side, 0, height), put(side, side, height), put(0, side, height), "Wall");
    NativeMesh mesh = soup.take("tower");
    setMeshHash(mesh);
    scene.meshes.push_back(mesh);
    scene.materials.push_back(flat("Wall", 0.8f, 0.1f, 0.1f));
    scene.materials.push_back(flat("Glass", 0.1f, 0.2f, 0.9f));
    NativeInstance shell;
    shell.mesh = 0;
    shell.kind = "walls";
    scene.instances.push_back(shell);
    return scene;
}

// Whether a mesh has a face within a distance of a point, looking the same way as the normal.
bool covers(const NativeMesh& mesh, Vec3 point, Vec3 normal, double within) {
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        const Vec3 a = nativekit::toVec(mesh.positions[mesh.indices[k]]);
        const Vec3 b = nativekit::toVec(mesh.positions[mesh.indices[k + 1]]);
        const Vec3 d = nativekit::toVec(mesh.positions[mesh.indices[k + 2]]);
        const Vec3 n = nativekit::triangleNormal(a, b, d);
        if (n.x * normal.x + n.y * normal.y + n.z * normal.z < 0.95) continue;
        const double off = (point.x - a.x) * n.x + (point.y - a.y) * n.y + (point.z - a.z) * n.z;
        if (std::abs(off) > within) continue;
        const Vec3 p{point.x - off * n.x, point.y - off * n.y, point.z - off * n.z};
        const auto inside = [&](Vec3 from, Vec3 to) {
            const Vec3 e{to.x - from.x, to.y - from.y, to.z - from.z};
            const Vec3 q{p.x - from.x, p.y - from.y, p.z - from.z};
            return (e.y * q.z - e.z * q.y) * n.x + (e.z * q.x - e.x * q.z) * n.y + (e.x * q.y - e.y * q.x) * n.z > -1e-6;
        };
        if (inside(a, b) && inside(b, d) && inside(d, a)) return true;
    }
    return false;
}

TEST_CASE("the far version of a tower of many panes leaves no side open") {
    for (const double turn : {0.0, 0.5}) {
        INFO("turned by " << turn);
        NativeScene scene = paneTower(turn);
        NativeFarBake bake;
        const long long triangles = makeNativeFarMesh(scene, nullptr, shapingOf(128), &bake);
        REQUIRE(bake.done);
        CHECK(triangles > 0);
        CHECK(triangles <= 1000);
        const NativeMesh& made = scene.meshes.back();
        const double c = std::cos(turn);
        const double s = std::sin(turn);
        int open = 0;
        for (int front = 0; front < 4; ++front) {
            for (double u = 0.5; u < 12.0; u += 1.0) {
                for (double z = 0.5; z < 40.0; z += 1.0) {
                    const double x = front == 0 ? u : front == 1 ? 12.0 : front == 2 ? 12.0 - u : 0.0;
                    const double y = front == 0 ? 0.0 : front == 1 ? u : front == 2 ? 12.0 : 12.0 - u;
                    const double nx = front == 1 ? 1.0 : front == 3 ? -1.0 : 0.0;
                    const double ny = front == 0 ? -1.0 : front == 2 ? 1.0 : 0.0;
                    if (!covers(made, {x * c - y * s, x * s + y * c, z}, {nx * c - ny * s, nx * s + ny * c, 0}, 0.3)) ++open;
                }
            }
        }
        CHECK(open == 0);
    }
}

TEST_CASE("see-through glass is dark in the far version, or shows its rooms when it has their pictures") {
    // The brightest pixel of the glass, which is the only blue in the picture.
    const auto glassOf = [](const NativeFarImage& image) {
        Pixel found{0, 0, 0};
        for (int y = 0; y < image.size; ++y) {
            for (int x = 0; x < image.size; ++x) {
                const Pixel p = at(image, x, y);
                if (p.b > p.r && p.b > found.b) found = p;
            }
        }
        return found;
    };
    const auto make = [](bool seeThrough) {
        NativeScene scene = boxWithWindow();
        if (seeThrough) scene.materials[1].alpha = NativeAlpha::Blend;
        NativeFarBake bake;
        makeNativeFarMesh(scene, nullptr, shapingOf(256), &bake);
        REQUIRE(bake.done);
        return bake.colour;
    };
    CHECK(near(glassOf(make(false)), 89, 124, 243, 4));
    // 0.05 of the glass colour and the dark shade, as the opaque glass Unreal shows nearer by.
    CHECK(near(glassOf(make(true)), 35, 43, 66, 4));
    nativeexport::State state;
    state.roomColour = std::array<float, 3>{0.2f, 0.3f, 0.5f};
    const nativeexport::Scope scope(state);
    state.fakeInteriors = true;
    CHECK(near(glassOf(make(true)), 124, 149, 188, 4));
    // Rooms behind clear glass are seen through its tint.
    state.fakeInteriors = false;
    CHECK(near(glassOf(make(true)), 39, 70, 180, 4));
}

TEST_CASE("the kept list of seen triangles gives the same far version after new paint and a new shape") {
    const fs::path file = scratch("seen") / "far_seen.bin";
    const auto repainted = [] {
        NativeScene scene = boxWithWindow();
        // Two sides of the box get a slot of their own, which puts the triangles in another order.
        NativeMesh& box = scene.meshes[0];
        std::rotate(box.indices.begin(), box.indices.begin() + 12, box.indices.end());
        const auto count = static_cast<std::uint32_t>(box.indices.size());
        NativeSubmesh painted = box.submeshes[0];
        painted.slot = "Glass";
        painted.firstIndex = count - 12;
        painted.indexCount = 12;
        box.submeshes[0].indexCount = count - 12;
        box.submeshes.push_back(painted);
        return scene;
    };
    const auto taller = [] {
        NativeScene scene = boxWithWindow();
        for (Float3& p : scene.meshes[0].positions) p.z *= 1.5f;
        return scene;
    };
    const auto same = [&](NativeScene with, NativeScene without) {
        NativeFarBake kept;
        kept.seenFile = file;
        NativeFarBake plain;
        REQUIRE(makeNativeFarMesh(with, nullptr, shapingOf(128), &kept) == makeNativeFarMesh(without, nullptr, shapingOf(128), &plain));
        REQUIRE(kept.done);
        REQUIRE(kept.colour.rgb == plain.colour.rgb);
        REQUIRE(kept.glow.rgb == plain.glow.rgb);
    };
    same(boxWithWindow(), boxWithWindow());
    REQUIRE(fs::exists(file));
    const auto written = fs::last_write_time(file);
    same(repainted(), repainted());
    REQUIRE(fs::last_write_time(file) == written);
    same(taller(), taller());
    REQUIRE(fs::last_write_time(file) != written);
}

TEST_CASE("the far baker puts the base colour where the surfaces are and glow only on the window") {
    NativeScene scene = boxWithWindow();
    NativeFarBake bake;
    const long long triangles = makeNativeFarMesh(scene, nullptr, shapingOf(256), &bake);
    REQUIRE(bake.done);
    CHECK(bake.warning.empty());
    CHECK(triangles >= 10);
    CHECK(triangles <= 12);
    REQUIRE(bake.hasGlow);
    REQUIRE(bake.colour.size == 256);
    REQUIRE(bake.glow.size == 256);
    REQUIRE(bake.colour.rgb.size() == 256u * 256u * 3u);

    const NativeInstance& far = scene.instances.back();
    CHECK(far.kind == "far");
    const NativeMesh& mesh = scene.meshes[far.mesh];
    REQUIRE(mesh.submeshes.size() == 1);
    CHECK(mesh.submeshes[0].slot == "Test_Far");
    REQUIRE(mesh.uvs.size() == 1);
    CHECK(mesh.uvs[0].size() == mesh.positions.size());
    for (const Float2& uv : mesh.uvs[0]) {
        CHECK(uv.x >= 0.0f);
        CHECK(uv.x <= 1.0f);
        CHECK(uv.y >= 0.0f);
        CHECK(uv.y <= 1.0f);
    }

    const int wallR = nativefar::encodeSrgb(0.8f);
    const int wallG = nativefar::encodeSrgb(0.1f);
    const int glassG = nativefar::encodeSrgb(0.2f);
    const int glassB = nativefar::encodeSrgb(0.9f);
    int wall = 0;
    int glass = 0;
    int glowOnGlass = 0;
    int glowElsewhere = 0;
    const double expected = nativefar::windowValue({4.02, 2.0, 1.6}, {1, 0, 0});
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const Pixel c = at(bake.colour, x, y);
            const Pixel g = at(bake.glow, x, y);
            const bool isWall = near(c, wallR, wallG, wallG);
            const bool isGlass = near(c, nativefar::encodeSrgb(0.1f), glassG, glassB);
            wall += isWall;
            glass += isGlass;
            if (g.g == 255) {
                (isGlass ? glowOnGlass : glowElsewhere)++;
                CHECK(g.r == static_cast<int>(std::lround(expected * 255.0)));
                CHECK(g.b == 0);
            }
        }
    }
    CHECK(wall > 1000);
    CHECK(glass > 100);
    CHECK(glowOnGlass > 100);
    CHECK(glowOnGlass >= glass * 9 / 10);
    // Only the spread past the edge of the window may glow outside it.
    CHECK(glowElsewhere < glowOnGlass / 2);
}

namespace {

nativefar::SourceTri sourceTri(Float3 a, Float3 b, Float3 c) {
    nativefar::SourceTri t;
    t.p[0] = a;
    t.p[1] = b;
    t.p[2] = c;
    return t;
}

// A flat quad as two triangles, anticlockwise seen from the side it faces (given by the corner order).
void quadTris(std::vector<nativefar::SourceTri>& out, Float3 a, Float3 b, Float3 c, Float3 d) {
    out.push_back(sourceTri(a, b, c));
    out.push_back(sourceTri(a, c, d));
}

}

TEST_CASE("only the faces that look out into the open are visible from outside") {
    std::vector<nativefar::SourceTri> tris;
    // A plate facing up with a second plate above it: the lower one is covered, the upper one is not.
    quadTris(tris, {0, 0, 0}, {4, 0, 0}, {4, 4, 0}, {0, 4, 0});
    quadTris(tris, {-1, -1, 1}, {5, -1, 1}, {5, 5, 1}, {-1, 5, 1});
    // Two walls 0.2 m apart and 1.5 m high that face each other, a narrow slot such as a window reveal. A slanted ray
    // would get out of it; a straight one does not.
    quadTris(tris, {10, 0, 0}, {10, 4, 0}, {10, 4, 1.5f}, {10, 0, 1.5f});
    quadTris(tris, {10.2f, 0, 0}, {10.2f, 0, 1.5f}, {10.2f, 4, 1.5f}, {10.2f, 4, 0});
    const std::vector<char> visible = nativefar::visibleFromOutside(tris);
    REQUIRE(visible.size() == 8);
    CHECK_FALSE(visible[0]);
    CHECK_FALSE(visible[1]);
    CHECK(visible[2]);
    CHECK(visible[3]);
    for (std::size_t i = 4; i < 8; ++i) CHECK_FALSE(visible[i]);
}

TEST_CASE("a mesh used many times is seen from outside just as its copies written out") {
    // A bumpy ball of 1,800 triangles placed in a row, one of them mirrored, with a plate that hides some.
    NativeMesh ball;
    constexpr int kRound = 30;
    for (int i = 0; i <= kRound; ++i) {
        for (int j = 0; j <= kRound; ++j) {
            const double a = 3.14159265 * i / kRound;
            const double b = 6.28318531 * j / kRound;
            const double r = 0.5 + 0.1 * std::sin(5 * a) * std::cos(4 * b);
            ball.positions.push_back({static_cast<float>(r * std::sin(a) * std::cos(b)), static_cast<float>(r * std::sin(a) * std::sin(b)),
                                      static_cast<float>(r * std::cos(a))});
        }
    }
    for (std::uint32_t i = 0; i < kRound; ++i) {
        for (std::uint32_t j = 0; j < kRound; ++j) {
            const std::uint32_t k = i * (kRound + 1) + j;
            for (const std::uint32_t v : {k, k + kRound + 1, k + 1, k + 1, k + kRound + 1, k + kRound + 2}) ball.indices.push_back(v);
        }
    }
    NativeMesh plate;
    plate.positions = {{-2, -2, 1.5f}, {2, -2, 1.5f}, {2, 2, 1.5f}, {-2, 2, 1.5f}};
    plate.indices = {0, 1, 2, 0, 2, 3};
    std::vector<nativefar::OpenView::Place> places;
    for (int i = 0; i < 6; ++i) {
        const double turn = 0.4 * i;
        const double size = i == 3 ? -1.2 : 1.0 + 0.1 * i;
        places.push_back({&ball, {size * std::cos(turn), size * std::sin(turn), 0, 0, -std::sin(turn), std::cos(turn), 0, 0, 0, 0, 1, 0, 1.1 * i, 0.2 * i, 0.1 * i, 1}});
    }
    places.push_back({&plate, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}});
    std::vector<nativefar::SourceTri> all;
    for (const nativefar::OpenView::Place& place : places) {
        for (std::size_t t = 0; t < place.mesh->indices.size() / 3; ++t) {
            const std::array<Float3, 3> p = nativefar::OpenView::placed(*place.mesh, place.transform, t);
            nativefar::SourceTri s;
            for (std::size_t c = 0; c < 3; ++c) s.p[c] = p[c];
            all.push_back(s);
        }
    }
    const std::vector<char> expected = nativefar::visibleFromOutside(all);
    const nativefar::OpenView view(places, {}, {});
    std::size_t different = 0;
    std::size_t hidden = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        different += view.sees({all[i].p[0], all[i].p[1], all[i].p[2]}) != (expected[i] != 0) ? 1 : 0;
        hidden += expected[i] == 0 ? 1 : 0;
    }
    CHECK(different == 0);
    CHECK(hidden > 100);
    CHECK(hidden < all.size() - 100);
}

TEST_CASE("a building with no window glass has no glow picture") {
    NativeScene scene = boxWithWindow();
    scene.instances.pop_back();
    NativeFarBake bake;
    makeNativeFarMesh(scene, nullptr, shapingOf(128), &bake);
    REQUIRE(bake.done);
    CHECK_FALSE(bake.hasGlow);
    CHECK(bake.glow.rgb.empty());
}

TEST_CASE("the baked picture is the same every time") {
    NativeFarBake first;
    NativeScene a = boxWithWindow();
    makeNativeFarMesh(a, nullptr, shapingOf(128), &first);
    NativeFarBake second;
    NativeScene b = boxWithWindow();
    makeNativeFarMesh(b, nullptr, shapingOf(128), &second);
    CHECK(first.colour.rgb == second.colour.rgb);
    CHECK(first.glow.rgb == second.glow.rgb);
    CHECK(a.meshes.back().hash == b.meshes.back().hash);
}

TEST_CASE("a material with a picture bakes the colour of the picture") {
    const fs::path folder = scratch("texture");
    const fs::path file = folder / "green.png";
    cv::Mat green(8, 8, CV_8UC3, cv::Scalar(0, 255, 0));
    REQUIRE(cv::imwrite(file.string(), green));
    NativeScene scene = boxWithWindow(file);
    // The box carries tiling UVs of one repeat across each face.
    NativeMesh& box = scene.meshes[0];
    box.uvs.assign(1, std::vector<Float2>(box.positions.size()));
    for (std::size_t i = 0; i < box.positions.size(); ++i) {
        box.uvs[0][i] = {box.positions[i].x * 0.25f + box.positions[i].y * 0.25f, box.positions[i].z * 0.33f};
    }
    setMeshHash(box);
    NativeFarBake bake;
    makeNativeFarMesh(scene, nullptr, shapingOf(128), &bake);
    REQUIRE(bake.done);
    int green255 = 0;
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            const Pixel p = at(bake.colour, x, y);
            if (near(p, 0, 255, 0, 1)) ++green255;
        }
    }
    CHECK(green255 > 500);
}

TEST_CASE("a floor of a room gives the window its room index") {
    NativeScene scene = boxWithWindow();
    NativeMesh floor = test::boxMesh({0.1, 0.1, -0.1}, {3.9, 3.9, 0.0}, "Floor");
    setMeshHash(floor);
    scene.meshes.push_back(floor);
    NativeInstance room;
    room.mesh = 2;
    room.kind = "floor";
    room.id = "room_a";
    room.interior = true;
    scene.instances.push_back(room);
    NativeFarBake bake;
    makeNativeFarMesh(scene, nullptr, shapingOf(128), &bake);
    REQUIRE(bake.done);
    int rooms = 0;
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            const Pixel g = at(bake.glow, x, y);
            if (g.g == 255 && g.b == 1) ++rooms;
        }
    }
    CHECK(rooms > 50);
}

TEST_CASE("the far step of a link writes the pictures and lists them as the far material's textures") {
    const fs::path root = scratch("step");
    nativeexport::State state;
    state.link = true;
    state.staging = root / "staging";
    state.outputRoot = root / "out";
    fs::create_directories(state.staging);
    NativeBuildInput input;
    NativeBuildContext context;
    context.input = &input;
    context.scene = boxWithWindow();
    context.shaping = shapingOf(128);
    {
        const nativeexport::Scope scope(state);
        for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
            if (step->id() == "far_proxy") REQUIRE(step->run(context).ok());
        }
    }
    CHECK(fs::exists(state.staging / "Textures" / "Test_Far_BaseColor.png"));
    CHECK(fs::exists(state.staging / "Textures" / "Test_Far_Glow.png"));
    const NativeMaterial* far = nullptr;
    for (const NativeMaterial& m : context.scene.materials) {
        if (m.key == "Test_Far") far = &m;
    }
    REQUIRE(far != nullptr);
    REQUIRE(far->textures.size() == 2);
    CHECK(far->textures[0].role == "base_color");
    CHECK(far->textures[0].colourSpace == "srgb");
    CHECK(far->textures[0].file == state.outputRoot / "Textures" / "Test_Far_BaseColor.png");
    CHECK(far->textures[0].width == 128);
    CHECK(far->textures[0].hash.size() == 16);
    CHECK(far->textures[1].role == "far_glow");
    CHECK(far->textures[1].colourSpace == "linear");
    CHECK(far->textures[1].file.filename() == "Test_Far_Glow.png");
    const cv::Mat read = cv::imread((state.staging / "Textures" / "Test_Far_BaseColor.png").string(), cv::IMREAD_COLOR);
    CHECK(read.cols == 128);
    CHECK(read.rows == 128);
    CHECK(context.scene.meshes[context.scene.instances.back().mesh].submeshes[0].slot == "Test_Far");
    // The report and the job of the send name the far version by its bundle and its picture.
    REQUIRE(state.farOutput);
    CHECK(state.farOutput->file == "Test_link.json");
    CHECK(state.farOutput->texture == "Test_Far_BaseColor.png");
    CHECK(state.farOutput->textureSize == 128);
    CHECK(state.farOutput->distance == context.shaping.farBudget.distance);
    CHECK(state.farOutput->sourceTriangles == 14); // twelve of the box and two of the pane
    CHECK(state.farOutput->triangles == meshTriangles(context.scene.meshes[context.scene.instances.back().mesh]));
    // The engine side makes the far material from the pictures, so the bundle lists neither.
    const LinkBundleMade made = makeLinkBundle(context.scene, root / "out", nullptr, {}, LinkBundleSettings{});
    REQUIRE(made.status.ok());
    CHECK(made.bundle.textures.empty());
    for (const LinkBundleMaterial& m : made.bundle.materials) CHECK(m.key != "Test_Far");
    CHECK(std::any_of(made.bundle.meshes.begin(), made.bundle.meshes.end(), [](const LinkBundleMesh& m) { return m.asset == "SM_Test_Far"; }));
}

TEST_CASE("a plain export writes the far version into a file of its own and leaves the building without it") {
    nativeexport::State state;
    state.link = false;
    state.staging = scratch("plain");
    NativeBuildInput input;
    NativeBuildContext context;
    context.input = &input;
    context.scene = boxWithWindow();
    context.shaping = shapingOf(128);
    const nativeexport::Scope scope(state);
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->id() == "far_proxy") REQUIRE(step->run(context).ok());
    }
    CHECK(context.scene.instances.size() == 2);
    CHECK(context.scene.meshes.size() == 2);
    CHECK(context.scene.materials.size() == 2);
    CHECK(fs::exists(state.staging / "Textures" / "Test_Far_BaseColor.png"));
    CHECK(fs::exists(state.staging / "Textures" / "Test_Far_Glow.png"));
    REQUIRE(state.plainFar.has_value());
    CHECK(state.plainFar->file == "Test_Far.glb");
    CHECK(state.plainFar->texture == "Test_Far_BaseColor.png");
    CHECK(state.plainFar->textureSize == 128);
    // The box has 12 triangles and the glass 2.
    CHECK(state.plainFar->sourceTriangles == 14);
    CHECK(state.plainFar->triangles > 0);
    GlbReadOptions options;
    options.imageFolder = state.staging / "read";
    const GlbRead read = readGlb(state.staging / "Test_Far.glb", options);
    REQUIRE(read.status.ok());
    REQUIRE(read.scene.meshes.size() == 1);
    CHECK(read.scene.meshes[0].name == "Test_Far");
    REQUIRE(read.scene.materials.size() == 1);
    REQUIRE(read.scene.materials[0].textures.size() == 1);
    CHECK(read.scene.materials[0].textures[0].width == 128);

    // A run that only checks bakes nothing.
    nativeexport::State check;
    check.staging = scratch("plain_check");
    check.write = false;
    const nativeexport::Scope checking(check);
    REQUIRE(test::runStep("far_proxy", context, NativePhase::Export).ok());
    CHECK_FALSE(check.plainFar.has_value());
    CHECK(context.scene.instances.size() == 2);
}

// A timing run on a built project, hidden from the normal run: PLYNTH_FAR_PERF_GLB is its build/building.glb, the
// pictures go to PLYNTH_FAR_PERF_OUT and the picture side is PLYNTH_FAR_PERF_SIZE (default 2048).
TEST_CASE("far bake timing of a built project", "[.far_perf]") {
    const char* glb = std::getenv("PLYNTH_FAR_PERF_GLB");
    const char* out = std::getenv("PLYNTH_FAR_PERF_OUT");
    if (glb == nullptr || out == nullptr) return;
    const char* sizeText = std::getenv("PLYNTH_FAR_PERF_SIZE");
    GlbReadOptions options;
    options.imageFolder = fs::path(out) / "images";
    const auto readStart = std::chrono::steady_clock::now();
    GlbRead read = readGlb(glb, options);
    REQUIRE(read.status.ok());
    const auto since = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    std::cout << "read the glb: " << since(readStart) << " ms, " << read.scene.instances.size() << " instances\n";
    NativeExportShaping shaping = shapingOf(sizeText != nullptr ? std::atoi(sizeText) : 2048);
    shaping.stem = "House";
    shaping.farBudget.triangles = 3000;
    for (int run = 0; run < 2; ++run) {
        NativeScene scene = read.scene;
        NativeFarBake bake;
        const auto start = std::chrono::steady_clock::now();
        const long long triangles = makeNativeFarMesh(scene, nullptr, shaping, &bake);
        std::cout << "far mesh and bake: " << since(start) << " ms (unwrap " << bake.unwrapMs << ", bake " << bake.bakeMs << "), "
                  << triangles << " triangles, done " << bake.done << " " << bake.warning << "\n";
        REQUIRE(bake.done);
        if (run == 1) {
            const auto pngStart = std::chrono::steady_clock::now();
            for (const auto& [name, image] : {std::pair<const char*, const NativeFarImage*>{"House_Far_BaseColor.png", &bake.colour},
                                              std::pair<const char*, const NativeFarImage*>{"House_Far_Glow.png", &bake.glow}}) {
                if (image->rgb.empty()) continue;
                cv::Mat rgb(image->size, image->size, CV_8UC3, const_cast<std::uint8_t*>(image->rgb.data()));
                cv::Mat bgr;
                cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
                cv::imwrite((fs::path(out) / name).string(), bgr);
            }
            std::cout << "png write: " << since(pngStart) << " ms\n";
        }
    }
}


namespace {

// A textured triangle soup for the side views.
struct Soup3 {
    std::vector<std::array<Float3, 3>> p;
    std::vector<std::array<Float2, 3>> uv;
    cv::Mat image;  // BGR
    bool vUp = false;
};

// Draws the soup from one side with no perspective: axis 0 or 1 is the way the camera looks along, sign its direction.
cv::Mat sideView(const Soup3& soup, int axis, int sign, Float3 lo, Float3 hi, int size) {
    cv::Mat out(size, size, CV_8UC3, cv::Scalar(235, 235, 235));
    std::vector<float> depth(static_cast<std::size_t>(size) * size, 1e30f);
    const int across = axis == 0 ? 1 : 0;
    const auto comp = [](const Float3& f, int a) { return a == 0 ? f.x : (a == 1 ? f.y : f.z); };
    const float a0 = comp(lo, across);
    const float a1 = comp(hi, across);
    const float z0 = lo.z;
    const float z1 = hi.z;
    const float extent = std::max(a1 - a0, z1 - z0) * 1.05f;
    const float ca = 0.5f * (a0 + a1);
    const float cz = 0.5f * (z0 + z1);
    for (std::size_t t = 0; t < soup.p.size(); ++t) {
        float sx[3], sy[3], sd[3];
        for (int c = 0; c < 3; ++c) {
            const float u = (comp(soup.p[t][c], across) - ca) / extent * (sign > 0 ? 1.0f : -1.0f);
            sx[c] = (u + 0.5f) * size;
            sy[c] = (0.5f - (soup.p[t][c].z - cz) / extent) * size;
            sd[c] = comp(soup.p[t][c], axis) * static_cast<float>(sign);
        }
        const float den = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (std::abs(den) < 1e-9f) continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
        const int x1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
        const int y1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float px = x + 0.5f;
                const float py = y + 0.5f;
                const float w1 = ((px - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (py - sy[0])) / den;
                const float w2 = ((sx[1] - sx[0]) * (py - sy[0]) - (px - sx[0]) * (sy[1] - sy[0])) / den;
                const float w0 = 1.0f - w1 - w2;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                const float d = w0 * sd[0] + w1 * sd[1] + w2 * sd[2];
                float& zb = depth[static_cast<std::size_t>(y) * size + x];
                if (d >= zb) continue;
                zb = d;
                const float u = w0 * soup.uv[t][0].x + w1 * soup.uv[t][1].x + w2 * soup.uv[t][2].x;
                float v = w0 * soup.uv[t][0].y + w1 * soup.uv[t][1].y + w2 * soup.uv[t][2].y;
                if (soup.vUp) v = 1.0f - v;
                const int tx = std::clamp(static_cast<int>(u * soup.image.cols), 0, soup.image.cols - 1);
                const int ty = std::clamp(static_cast<int>(v * soup.image.rows), 0, soup.image.rows - 1);
                out.at<cv::Vec3b>(y, x) = soup.image.at<cv::Vec3b>(ty, tx);
            }
        }
    }
    return out;
}

Soup3 soupOfMesh(const NativeMesh& mesh, const fs::path& picture) {
    Soup3 soup;
    soup.image = cv::imread(picture.string(), cv::IMREAD_COLOR);
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        std::array<Float3, 3> p;
        std::array<Float2, 3> uv;
        for (int c = 0; c < 3; ++c) {
            p[static_cast<std::size_t>(c)] = mesh.positions[mesh.indices[k + static_cast<std::size_t>(c)]];
            uv[static_cast<std::size_t>(c)] = mesh.uvs[0][mesh.indices[k + static_cast<std::size_t>(c)]];
        }
        soup.p.push_back(p);
        soup.uv.push_back(uv);
    }
    return soup;
}

Soup3 soupOfFbx(const fs::path& fbxFile, const fs::path& picture) {
    Soup3 soup;
    soup.vUp = true;
    soup.image = cv::imread(picture.string(), cv::IMREAD_COLOR);
    ufbx_load_opts opts = {};
    opts.target_axes = ufbx_axes_right_handed_z_up;
    opts.target_unit_meters = 1.0f;
    ufbx_error error;
    ufbx_scene* fbx = ufbx_load_file(fbxFile.string().c_str(), &opts, &error);
    REQUIRE(fbx != nullptr);
    for (std::size_t ni = 0; ni < fbx->nodes.count; ++ni) {
        const ufbx_node* node = fbx->nodes.data[ni];
        const ufbx_mesh* fm = node->mesh;
        if (!fm || fm->num_faces == 0) continue;
        std::vector<std::uint32_t> tri(fm->max_face_triangles * 3);
        for (std::size_t f = 0; f < fm->num_faces; ++f) {
            const std::uint32_t n = ufbx_triangulate_face(tri.data(), tri.size(), fm, fm->faces.data[f]);
            for (std::uint32_t t = 0; t < n; ++t) {
                std::array<Float3, 3> p;
                std::array<Float2, 3> uv;
                for (std::uint32_t c = 0; c < 3; ++c) {
                    const std::uint32_t corner = tri[t * 3 + c];
                    const ufbx_vec3 w = ufbx_transform_position(&node->geometry_to_world, ufbx_get_vertex_vec3(&fm->vertex_position, corner));
                    p[c] = {static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)};
                    const ufbx_vec2 u = ufbx_get_vertex_vec2(&fm->vertex_uv, corner);
                    uv[c] = {static_cast<float>(u.x), static_cast<float>(u.y)};
                }
                soup.p.push_back(p);
                soup.uv.push_back(uv);
            }
        }
    }
    ufbx_free_scene(fbx);
    return soup;
}

}

namespace {

// The full detail building as triangles with their materials, for the reference picture: every instance but the items
// and the site, which hide behind the shell or lie beside it.
struct Reference {
    std::vector<nativefar::SourceTri> tris;
    std::vector<nativefar::BakeMaterial> materials;
};

Reference referenceOf(const NativeScene& scene) {
    Reference ref;
    std::map<std::string, std::int32_t> byKey;
    std::map<std::string, std::int32_t> bySlot;
    for (const NativeMaterial& m : scene.materials) {
        nativefar::BakeMaterial b;
        b.name = m.key;
        b.colour = {m.baseColour[0], m.baseColour[1], m.baseColour[2]};
        for (const LibraryTexture& t : m.textures) {
            if (t.role == "base_color" && !t.file.empty()) b.texture = t.file;
        }
        byKey.emplace(m.key, static_cast<std::int32_t>(ref.materials.size()));
        bySlot.emplace(m.slot, static_cast<std::int32_t>(ref.materials.size()));
        ref.materials.push_back(b);
    }
    const std::int32_t neutral = static_cast<std::int32_t>(ref.materials.size());
    ref.materials.push_back(nativefar::BakeMaterial{});
    for (const NativeInstance& inst : scene.instances) {
        if (inst.kind == "item" || inst.kind == "site" || inst.kind == "far" || inst.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
        const NativeMatrix& m = inst.transform;
        const auto place = [&](Float3 p) {
            return Float3{static_cast<float>(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), static_cast<float>(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
                          static_cast<float>(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
        };
        for (std::size_t si = 0; si < mesh.submeshes.size(); ++si) {
            const NativeSubmesh& sub = mesh.submeshes[si];
            std::int32_t material = neutral;
            if (si < inst.materials.size() && !inst.materials[si].empty() && byKey.count(inst.materials[si])) material = byKey[inst.materials[si]];
            else if (byKey.count(sub.slot)) material = byKey[sub.slot];
            else if (bySlot.count(sub.slot)) material = bySlot[sub.slot];
            for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
                nativefar::SourceTri t;
                for (int c = 0; c < 3; ++c) {
                    const std::uint32_t i = mesh.indices[k + static_cast<std::uint32_t>(c)];
                    t.p[c] = place(mesh.positions[i]);
                    t.uv[c] = hasUv ? mesh.uvs[0][i] : Float2{};
                }
                t.material = material;
                ref.tris.push_back(t);
            }
        }
    }
    // The far version closes every opening with a dark back plane, so the reference closes the doorways the same way: a flat
    // quad at the middle of each door's depth over the sides it spans (windows have their glass).
    nativefar::BakeMaterial back;
    back.colour = {0.03f, 0.03f, 0.035f};
    const std::int32_t backMaterial = static_cast<std::int32_t>(ref.materials.size());
    ref.materials.push_back(back);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.kind != "door" || inst.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const NativeMatrix& m = inst.transform;
        float lo[3] = {1e30f, 1e30f, 1e30f};
        float hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Float3& p : mesh.positions) {
            const float w[3] = {static_cast<float>(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), static_cast<float>(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
                                static_cast<float>(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], w[a]);
                hi[a] = std::max(hi[a], w[a]);
            }
        }
        const int thin = (hi[0] - lo[0]) < (hi[1] - lo[1]) ? 0 : 1;
        const int wide = 1 - thin;
        const float mid = 0.5f * (lo[thin] + hi[thin]);
        const auto corner = [&](float across, float z) {
            Float3 f;
            float* c[3] = {&f.x, &f.y, &f.z};
            *c[thin] = mid;
            *c[wide] = across;
            *c[2] = z;
            return f;
        };
        nativefar::SourceTri a;
        a.p[0] = corner(lo[wide], lo[2]);
        a.p[1] = corner(hi[wide], lo[2]);
        a.p[2] = corner(hi[wide], hi[2]);
        a.material = backMaterial;
        nativefar::SourceTri b = a;
        b.p[1] = a.p[2];
        b.p[2] = corner(lo[wide], hi[2]);
        ref.tris.push_back(a);
        ref.tris.push_back(b);
    }
    return ref;
}

// The reference from one side, drawn as sideView draws the far mesh.
cv::Mat referenceView(const Reference& ref, int axis, int sign, Float3 lo, Float3 hi, int size) {
    const nativefar::ColourSampler sampler(ref.materials);
    cv::Mat out(size, size, CV_8UC3, cv::Scalar(235, 235, 235));
    std::vector<float> depth(static_cast<std::size_t>(size) * size, 1e30f);
    const int across = axis == 0 ? 1 : 0;
    const auto comp = [](const Float3& f, int a) { return a == 0 ? f.x : (a == 1 ? f.y : f.z); };
    const float extent = std::max(comp(hi, across) - comp(lo, across), hi.z - lo.z) * 1.05f;
    const float ca = 0.5f * (comp(lo, across) + comp(hi, across));
    const float cz = 0.5f * (lo.z + hi.z);
    const float metresPerPixel = extent / static_cast<float>(size);
    for (const nativefar::SourceTri& t : ref.tris) {
        float sx[3], sy[3], sd[3];
        for (int c = 0; c < 3; ++c) {
            const float u = (comp(t.p[c], across) - ca) / extent * (sign > 0 ? 1.0f : -1.0f);
            sx[c] = (u + 0.5f) * size;
            sy[c] = (0.5f - (t.p[c].z - cz) / extent) * size;
            sd[c] = comp(t.p[c], axis) * static_cast<float>(sign);
        }
        const float den = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (std::abs(den) < 1e-9f) continue;
        const float wx = (t.p[1].x - t.p[0].x), wy = (t.p[1].y - t.p[0].y), wz = (t.p[1].z - t.p[0].z);
        const float vx = (t.p[2].x - t.p[0].x), vy = (t.p[2].y - t.p[0].y), vz = (t.p[2].z - t.p[0].z);
        const float cx = wy * vz - wz * vy, cy = wz * vx - wx * vz, cz2 = wx * vy - wy * vx;
        const float worldArea = 0.5f * std::sqrt(cx * cx + cy * cy + cz2 * cz2);
        const float uvArea = 0.5f * std::abs((t.uv[1].x - t.uv[0].x) * (t.uv[2].y - t.uv[0].y) - (t.uv[2].x - t.uv[0].x) * (t.uv[1].y - t.uv[0].y));
        const float uvPerMetre = worldArea > 1e-12f ? std::sqrt(uvArea / worldArea) : 0.0f;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
        const int x1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
        const int y1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float px = x + 0.5f, py = y + 0.5f;
                const float w1 = ((px - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (py - sy[0])) / den;
                const float w2 = ((sx[1] - sx[0]) * (py - sy[0]) - (px - sx[0]) * (sy[1] - sy[0])) / den;
                const float w0 = 1.0f - w1 - w2;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                const float d = w0 * sd[0] + w1 * sd[1] + w2 * sd[2];
                float& zb = depth[static_cast<std::size_t>(y) * size + x];
                if (d >= zb) continue;
                zb = d;
                const float u = w0 * t.uv[0].x + w1 * t.uv[1].x + w2 * t.uv[2].x;
                const float v = w0 * t.uv[0].y + w1 * t.uv[1].y + w2 * t.uv[2].y;
                const std::array<float, 3> rgb = sampler.colour(t.material, u, v, metresPerPixel, uvPerMetre);
                out.at<cv::Vec3b>(y, x) = cv::Vec3b(nativefar::encodeSrgb(rgb[2]), nativefar::encodeSrgb(rgb[1]), nativefar::encodeSrgb(rgb[0]));
            }
        }
    }
    return out;
}

}



// Compares what the native build gave each object and slot with the Blender build of the same project, which stays
// read only. PLYNTH_FAR_PERF_GLB is the native build/building.glb and PLYNTH_FAR_PERF_BLENDER_BUILD the Blender build
// folder (materials.json).
TEST_CASE("native materials equal the Blender build object by object", "[.material_parity]") {
    const char* glb = std::getenv("PLYNTH_FAR_PERF_GLB");
    const char* blenderBuild = std::getenv("PLYNTH_FAR_PERF_BLENDER_BUILD");
    if (glb == nullptr || blenderBuild == nullptr) return;
    const GlbRead read = readGlb(glb);
    REQUIRE(read.status.ok());
    std::ifstream in(fs::path(blenderBuild) / "materials.json");
    REQUIRE(in);
    const Json blender = Json::parse(in);
    std::map<std::string, const NativeMaterial*> nativeBySlot;
    std::map<std::string, const NativeMaterial*> nativeByKey;
    for (const NativeMaterial& m : read.scene.materials) {
        nativeByKey[m.key] = &m;
        if (m.key == m.slot) nativeBySlot[m.slot] = &m;
    }
    std::vector<std::string> mismatches;
    for (const Json& m : blender["materials"]) {
        const std::string name = m["name"].get<std::string>();
        const std::string library = m["material"].is_string() ? m["material"].get<std::string>() : std::string();
        const auto found = nativeByKey.find(name);
        if (found == nativeByKey.end()) {
            mismatches.push_back("material " + name + " is missing from the native build");
        } else if (found->second->library != library) {
            mismatches.push_back("material " + name + ": Blender " + library + ", native " + found->second->library);
        }
    }
    std::map<std::string, std::set<std::string>> nativeSlots;
    for (const NativeInstance& inst : read.scene.instances) {
        if (inst.mesh >= read.scene.meshes.size()) continue;
        const NativeMesh& mesh = read.scene.meshes[inst.mesh];
        for (std::size_t si = 0; si < mesh.submeshes.size(); ++si) {
            const std::string key = si < inst.materials.size() && !inst.materials[si].empty() ? inst.materials[si] : mesh.submeshes[si].slot;
            nativeSlots[inst.object].insert(key);
        }
    }
    for (const Json& o : blender["objects"]) {
        const std::string name = o["name"].get<std::string>();
        const auto found = nativeSlots.find(name);
        if (found == nativeSlots.end()) continue;
        for (const Json& slot : o["slots"]) {
            if (found->second.count(slot.get<std::string>()) == 0) mismatches.push_back("object " + name + " has no slot " + slot.get<std::string>());
        }
    }
    for (const std::string& line : mismatches) std::cout << "mismatch: " << line << "\n";
    std::cout << mismatches.size() << " mismatches\n";
    CHECK(mismatches.empty());
}

}
