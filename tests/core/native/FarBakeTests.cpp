#include "StepTestSupport.h"

#include "native/steps/ExportState.h"
#include "native/steps/FarBake.h"

#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/NativeFarBake.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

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

TEST_CASE("the far baker puts the base colour where the surfaces are and glow only on the window") {
    NativeScene scene = boxWithWindow();
    NativeFarBake bake;
    const long long triangles = makeNativeFarMesh(scene, nullptr, shapingOf(256), &bake);
    REQUIRE(bake.done);
    CHECK(bake.warning.empty());
    CHECK(triangles == 12);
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
}

TEST_CASE("a plain export keeps the far mesh as it was, with no picture") {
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
    CHECK_FALSE(fs::exists(state.staging / "Textures"));
    CHECK(context.scene.instances.back().kind == "far");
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

}
