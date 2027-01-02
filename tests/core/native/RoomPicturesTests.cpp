#include "NativeTestScene.h"
#include "StepTestSupport.h"
#include "../SchemaSupport.h"

#include "native/steps/RoomPictures.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::nativerooms;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

// A room box of a size with its floor at height z.
RoomBox box(const std::string& id, double x, double y, double z = 0.0, std::optional<double> ceiling = std::nullopt)
{
    return RoomBox{id, {0.0, 0.0, z}, {x, y, z}, ceiling};
}

Picture flatPicture(int width, int height, float value)
{
    Picture p;
    p.width = width;
    p.height = height;
    p.rgb.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3, value);
    return p;
}

std::array<float, 3> at(const Picture& p, int x, int y)
{
    const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(p.width) + static_cast<std::size_t>(x)) * 3;
    return {p.rgb[i], p.rgb[i + 1], p.rgb[i + 2]};
}

float meanOf(const Picture& p, std::size_t channel)
{
    double sum = 0.0;
    for (std::size_t i = channel; i < p.rgb.size(); i += 3) sum += p.rgb[i];
    return static_cast<float>(sum / (static_cast<double>(p.rgb.size()) / 3.0));
}

void addMaterial(NativeScene& scene, const std::string& slot, float r, float g, float b)
{
    NativeMaterial m;
    m.key = slot;
    m.slot = slot;
    m.baseColour = {r, g, b, 1.0f};
    m.roughness = 0.9f;
    m.hash = std::string(39, 'a') + std::to_string(scene.materials.size() % 10);
    scene.materials.push_back(m);
}

// Adds a closed box to the scene as an object of a kind.
void addBox(NativeScene& scene, Vec3 lo, Vec3 hi, const std::string& slot, const std::string& kind, const Id& id)
{
    NativeMesh mesh = boxMesh(lo, hi, slot);
    mesh.name = "SM_Sample_f1_" + id + "_" + slot;
    mesh.uvs.assign(1, {});
    for (const Float3& p : mesh.positions) mesh.uvs[0].push_back(Float2{p.x + p.z, p.y + p.z});
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = "f1_" + id + "_" + slot;
    inst.kind = kind;
    inst.id = id;
    inst.floor = "f1";
    inst.group = "shell";
    scene.instances.push_back(inst);
}

// A closed room 4 m wide, 3 m deep and 2.7 m high: a red back wall, a green floor, a blue wall where the window is and
// the rest white.
NativeScene closedRoom()
{
    NativeScene scene;
    scene.building = "Sample";
    addMaterial(scene, "Back", 0.8f, 0.05f, 0.05f);
    addMaterial(scene, "Ground_Floor", 0.05f, 0.6f, 0.05f);
    addMaterial(scene, "Front", 0.05f, 0.05f, 0.8f);
    addMaterial(scene, "White", 0.8f, 0.8f, 0.8f);
    addBox(scene, {0, 0, -0.2}, {4, 3, 0}, "Ground_Floor", "floor", "r1");
    addBox(scene, {0, 0, 2.7}, {4, 3, 2.9}, "White", "ceiling", "r1");
    addBox(scene, {-0.2, 3, 0}, {4.2, 3.2, 2.7}, "Back", "walls", "w1");
    addBox(scene, {-0.2, -0.2, 0}, {4.2, 0, 2.7}, "Front", "walls", "w2");
    addBox(scene, {-0.2, 0, 0}, {0, 3, 2.7}, "White", "walls", "w3");
    addBox(scene, {4, 0, 0}, {4.2, 3, 2.7}, "White", "walls", "w4");
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 2.7}};
    scene.tags = {"Plynth.Building"};
    return scene;
}

RoomView viewOfRoom(const NativeScene& scene)
{
    const std::vector<RoomBox> rooms = pickRooms(roomBoxes(scene));
    REQUIRE(rooms.size() == 1);
    return viewOf(rooms[0]);
}

// A project folder whose native build is a scene, exported with small room pictures.
struct RoomExport {
    explicit RoomExport(const std::string& tag, const NativeScene& scene) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request(ExportProfile profile) const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        r.settings.profile = profile;
        r.settings.shaping.fakeInteriors = true;
        r.settings.shaping.fakeInteriorsCell = 32;
        if (profile == ExportProfile::Unreal) r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
        return r;
    }

    // A folder with one picture of one colour for each name, given as red, green and blue.
    fs::path pictures(const std::map<std::string, std::array<int, 3>>& colours) const
    {
        const fs::path folder = dir.path() / "rooms";
        fs::create_directories(folder);
        for (const auto& [name, c] : colours) {
            const cv::Mat image(40, 60, CV_8UC3, cv::Scalar(c[2], c[1], c[0]));
            std::vector<unsigned char> bytes;
            REQUIRE(cv::imencode(".png", image, bytes));
            std::ofstream out(folder / name, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        return folder;
    }

    TempDir dir;
    Project project;
};

nlohmann::json readJsonFile(const fs::path& file)
{
    return nlohmann::json::parse(readTextFile(file));
}

cv::Mat readImage(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return {};
    return cv::imdecode(bytes, cv::IMREAD_COLOR);
}

}

TEST_CASE("the largest rooms are pictured first, tiny ones never and at most eight", "[core][native][interiors]") {
    std::vector<RoomBox> rooms{box("hall", 1.0, 6.0), box("bed", 3.0, 4.0), box("living", 6.0, 5.0)};
    for (int i = 0; i < 10; ++i) rooms.push_back(box("r" + std::to_string(i), 2.0, 2.0));
    const std::vector<RoomBox> picked = pickRooms(rooms);
    REQUIRE(picked.size() == 8);
    CHECK(picked[0].id == "living");
    CHECK(picked[1].id == "bed");
    // Equal rooms go by their id, so the atlas keeps its order between exports.
    for (int i = 0; i < 6; ++i) CHECK(picked[static_cast<std::size_t>(i) + 2].id == "r" + std::to_string(i));
}

TEST_CASE("the camera stands as far before the long wall as the room is deep", "[core][native][interiors]") {
    const RoomView view = viewOf(box("living", 6.0, 4.0, 3.0, 5.8));
    CHECK(view.width == Approx(6.0));
    CHECK(view.depth == Approx(4.0));
    CHECK(view.height == Approx(2.8));
    CHECK(view.distance == Approx(4.0));
    CHECK(view.direction == std::array<double, 3>{0.0, 1.0, 0.0});
    CHECK(view.camera[0] == Approx(3.0));
    CHECK(view.camera[1] == Approx(-4.0));
    CHECK(view.camera[2] == Approx(4.4));
    // The back wall takes the far fraction of the picture.
    CHECK(view.distance / (view.distance + view.depth) == Approx(kFarFraction));

    // A room deeper than wide is seen along x, and one without a ceiling, or with one too low, is 2.7 m high.
    const RoomView turned = viewOf(box("deep", 3.0, 7.0));
    CHECK(turned.direction == std::array<double, 3>{1.0, 0.0, 0.0});
    CHECK(turned.width == Approx(7.0));
    CHECK(turned.depth == Approx(3.0));
    CHECK(turned.camera[0] == Approx(-3.0));
    CHECK(turned.height == Approx(2.7));
    CHECK(viewOf(box("low", 3.0, 3.0, 1.0, 1.4)).height == Approx(2.7));
}

TEST_CASE("a view is rendered at the shape of its window wall", "[core][native][interiors]") {
    RoomView view;
    view.width = 6.0;
    view.height = 3.0;
    CHECK(renderSize(view, 1024) == std::pair<int, int>{1024, 512});
    view.width = 2.0;
    CHECK(renderSize(view, 1024) == std::pair<int, int>{683, 1024});
    view.width = 100.0;
    CHECK(renderSize(view, 64) == std::pair<int, int>{64, 16});
}

TEST_CASE("the atlas has four pictures to a row and repeats the first in an empty place", "[core][native][interiors]") {
    CHECK(gridOf(1) == std::pair<int, int>{1, 1});
    CHECK(gridOf(4) == std::pair<int, int>{4, 1});
    CHECK(gridOf(5) == std::pair<int, int>{4, 2});
    CHECK(gridOf(8) == std::pair<int, int>{4, 2});
    std::vector<Picture> cells;
    for (const float value : {0.1f, 0.2f, 0.3f, 0.4f, 0.5f}) cells.push_back(flatPicture(4, 4, value));
    const Picture atlas = atlasOf(cells, 4);
    CHECK(atlas.width == 16);
    CHECK(atlas.height == 8);
    CHECK(at(atlas, 0, 0)[0] == 0.1f);
    CHECK(at(atlas, 12, 0)[0] == 0.4f);
    CHECK(at(atlas, 0, 4)[0] == 0.5f);
    CHECK(at(atlas, 4, 4)[0] == 0.1f);
    CHECK(at(atlas, 15, 7)[2] == 0.1f);
}

TEST_CASE("a large picture is averaged to a cell and a small one keeps its pixels", "[core][native][interiors]") {
    Picture big = flatPicture(8, 8, 0.0f);
    for (std::size_t i = 0; i < big.rgb.size(); ++i) {
        if ((i / 3) % 8 >= 4) big.rgb[i] = 1.0f;
    }
    const Picture halved = toCell(big, 2);
    CHECK(at(halved, 0, 0)[0] == Approx(0.0));
    CHECK(at(halved, 1, 0)[0] == Approx(1.0));
    CHECK(at(halved, 0, 1)[1] == Approx(0.0));

    Picture tiny = flatPicture(2, 2, 0.0f);
    for (std::size_t i = 0; i < tiny.rgb.size(); ++i) tiny.rgb[i] = static_cast<float>(i) / 16.0f;
    const Picture grown = toCell(tiny, 4);
    CHECK(at(grown, 0, 0) == at(tiny, 0, 0));
    CHECK(at(grown, 1, 1) == at(tiny, 0, 0));
    CHECK(at(grown, 3, 0) == at(tiny, 1, 0));
    CHECK(at(grown, 3, 3) == at(tiny, 1, 1));

    // Wider than the cell and lower: averaged across, repeated down.
    const Picture wide = toCell(flatPicture(9, 3, 1.0f), 6);
    CHECK(std::all_of(wide.rgb.begin(), wide.rgb.end(), [](float v) { return v == 1.0f; }));
}

TEST_CASE("the interiors file has what the engine reads", "[core][native][interiors]") {
    std::vector<RoomView> views(3);
    const double sizes[3][3] = {{4.0, 2.7, 3.0}, {6.0, 3.0, 5.0}, {5.0, 2.8, 4.0}};
    for (std::size_t i = 0; i < 3; ++i) {
        views[i].width = sizes[i][0];
        views[i].height = sizes[i][1];
        views[i].depth = sizes[i][2];
    }
    CHECK(roomSize(views) == std::array<double, 3>{5.0, 2.8, 4.0});
    CHECK(roomSize({}) == std::array<double, 3>{4.0, 2.7, 4.0});
    const auto doc = interiorsDoc("Textures/T_A_Interiors.png", {5.0, 2.8, 4.0}, {{"r1", ""}, {"", "b.png"}});
    CHECK(nlohmann::json::parse(doc.dump()) == nlohmann::json::parse(R"({"format": "plynth-interiors", "version": 1,
        "atlas": "Textures/T_A_Interiors.png", "columns": 2, "rows": 1, "rooms": 2, "room_size": [5.0, 2.8, 4.0],
        "far_fraction": 0.5, "pictures": [{"source": "room", "room": "r1"}, {"source": "folder", "file": "b.png"}]})"));
}

TEST_CASE("the room boxes come from the floors and ceilings where they stand", "[core][native][interiors]") {
    NativeScene scene = closedRoom();
    for (NativeInstance& inst : scene.instances) {
        inst.transform[12] = 10.0;
        inst.transform[14] = 3.0;
    }
    const std::vector<RoomBox> rooms = roomBoxes(scene);
    REQUIRE(rooms.size() == 1);
    CHECK(rooms[0].id == "r1");
    CHECK(rooms[0].low[0] == Approx(10.0));
    CHECK(rooms[0].high[0] == Approx(14.0));
    CHECK(rooms[0].high[1] == Approx(3.0));
    CHECK(rooms[0].low[2] == Approx(3.0)); // the top of the floor
    REQUIRE(rooms[0].ceiling.has_value());
    CHECK(*rooms[0].ceiling == Approx(5.7)); // the underside of the ceiling
}

TEST_CASE("a room picture shows the room without its window wall, the same each time", "[core][native][interiors]") {
    const NativeScene scene = closedRoom();
    const RoomView view = viewOfRoom(scene);
    CHECK(view.width == Approx(4.0));
    CHECK(view.depth == Approx(3.0));
    const RoomRenderer renderer(scene, 4.0 / 32.0);
    const Picture picture = renderer.render(view, 32);
    REQUIRE(picture.width == 32);
    REQUIRE(picture.height == 22);
    // The back wall is the middle half of the picture, the floor runs up to it from the lower edge.
    const std::array<float, 3> back = at(picture, 16, 11);
    CHECK(back[0] > back[1] + 0.2f);
    CHECK(back[0] > back[2] + 0.2f);
    const std::array<float, 3> floor = at(picture, 16, 20);
    CHECK(floor[1] > floor[0] + 0.1f);
    CHECK(floor[1] > floor[2] + 0.1f);
    // The side walls and the ceiling are white, coloured a little by the light the room throws back.
    for (const std::array<float, 3>& white : {at(picture, 1, 11), at(picture, 30, 11), at(picture, 16, 1)}) {
        CHECK(*std::min_element(white.begin(), white.end()) > 0.2f);
    }
    // Nothing is black and nothing is burnt out all over.
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(meanOf(picture, c) > 0.1f);
        CHECK(meanOf(picture, c) < 0.95f);
    }
    CHECK(renderer.render(view, 32).rgb == picture.rgb);
    CHECK(RoomRenderer(scene, 4.0 / 32.0).render(view, 32).rgb == picture.rgb);

    std::stop_source stop;
    stop.request_stop();
    CHECK(renderer.render(view, 32, stop.get_token()).rgb.empty());
}

TEST_CASE("a room picture shows furniture, sees through clear panes and holes, and takes the building's lamps", "[core][native][interiors]") {
    const NativeScene empty = closedRoom();
    const RoomView view = viewOfRoom(empty);
    const auto render = [&](const NativeScene& scene) { return RoomRenderer(scene, 4.0 / 32.0).render(view, 32); };
    const Picture bare = render(empty);

    // A yellow box before the back wall hides the red.
    NativeScene furnished = empty;
    addMaterial(furnished, "Sofa", 0.8f, 0.7f, 0.02f);
    addBox(furnished, {1.0, 1.5, 0.5}, {3.0, 2.0, 2.2}, "Sofa", "item", "i1");
    const std::array<float, 3> sofa = at(render(furnished), 16, 11);
    CHECK(sofa[1] > sofa[2] + 0.2f);
    CHECK(sofa[1] > at(bare, 16, 11)[1] + 0.2f);

    // The same box as a pane that lets everything through, or as a cut-out that is all hole, changes nothing.
    for (const NativeAlpha mode : {NativeAlpha::Blend, NativeAlpha::Mask}) {
        NativeScene clear = furnished;
        clear.materials.back().alpha = mode;
        clear.materials.back().baseColour[3] = 0.0f;
        const std::array<float, 3> seen = at(render(clear), 16, 11);
        for (std::size_t c = 0; c < 3; ++c) CHECK(seen[c] == Approx(at(bare, 16, 11)[c]).margin(0.02));
    }

    // A red lamp of the building lights the room.
    NativeScene lit = empty;
    AssemblyComponent lamp;
    lamp.name = "Light_l1";
    lamp.kind = AssemblyComponentKind::Light;
    lamp.light = AssemblyLightKind::Point;
    lamp.intensityLm = 1600.0;
    lamp.color = {1.0, 0.0, 0.0};
    lamp.transform.location = {2.0, 1.5, 2.0};
    lit.others.push_back(lamp);
    CHECK(meanOf(render(lit), 0) > meanOf(bare, 0) + 0.02f);

    // The far version of the building never hides a room.
    NativeScene distant = empty;
    addBox(distant, {-1, -1, -1}, {5, 4, 4}, "Front", "far", "far1");
    CHECK(render(distant).rgb == bare.rgb);
}

TEST_CASE("the material pictures show on the walls of a room picture", "[core][native][interiors]") {
    TempDir dir("rooms-textures");
    const fs::path file = dir.path() / "blue.png";
    const cv::Mat blue(8, 8, CV_8UC3, cv::Scalar(230, 20, 20)); // OpenCV's order: blue, green, red
    std::vector<unsigned char> bytes;
    REQUIRE(cv::imencode(".png", blue, bytes));
    {
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    NativeScene scene = closedRoom();
    LibraryTexture texture;
    texture.file = file;
    texture.role = "base_color";
    texture.colourSpace = "srgb";
    scene.materials[0].baseColour = {1.0f, 1.0f, 1.0f, 1.0f};
    scene.materials[0].textures = {texture};
    const RoomView view = viewOfRoom(scene);
    const std::array<float, 3> back = at(RoomRenderer(scene, 4.0 / 32.0).render(view, 32), 16, 11);
    CHECK(back[2] > back[0] + 0.2f);
    CHECK(back[2] > back[1] + 0.2f);
}

TEST_CASE("an export with fake interiors writes the atlas and the interiors file for both profiles", "[core][native][export][interiors]") {
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        RoomExport f("rooms-export", closedRoom());
        const ExportRequest request = f.request(profile);
        const ExportReport report = runExport(request);
        requireOk(report.status);
        REQUIRE(report.interiors.has_value());
        const fs::path out = profile == ExportProfile::Unreal ? request.outputFolder : f.dir.path() / "export";
        CHECK(report.interiors->rooms == 1);
        CHECK(report.interiors->atlas == "Textures/T_Sample_Interiors.png");
        CHECK(report.interiors->columns == 1);
        CHECK(report.interiors->rows == 1);
        CHECK(report.interiors->roomSize == std::array<double, 3>{4.0, 2.7, 3.0});
        CHECK(report.interiors->file == out / "Sample_interiors.json");
        CHECK(std::any_of(report.steps.begin(), report.steps.end(), [](const BuildStepTime& s) { return s.step == "fake_interiors"; }));

        const nlohmann::json doc = readJsonFile(out / "Sample_interiors.json");
        CHECK(doc.at("format") == "plynth-interiors");
        CHECK(doc.at("rooms") == 1);
        CHECK(doc.at("room_size") == nlohmann::json::array({4.0, 2.7, 3.0}));
        CHECK(doc.at("pictures") == nlohmann::json::parse(R"([{"source": "room", "room": "r1"}])"));
        const cv::Mat atlas = readImage(out / "Textures" / "T_Sample_Interiors.png");
        REQUIRE(atlas.cols == 32);
        REQUIRE(atlas.rows == 32);
        const cv::Vec3b back = atlas.at<cv::Vec3b>(16, 16);
        CHECK(back[2] > back[1] + 50);

        const nlohmann::json written = readJsonFile(report.reportFile);
        INFO(schemaProblem("export-report.schema.json", written));
        CHECK(schemaProblem("export-report.schema.json", written).empty());
        CHECK(written.at("interiors").at("rooms") == 1);
        const ExportReportRead read = readExportReportIn(out);
        requireOk(read.status);
        CHECK(read.report.interiors == report.interiors);

        // The same export without the switch leaves none of it behind.
        ExportRequest off = request;
        off.settings.shaping.fakeInteriors = false;
        const ExportReport without = runExport(off);
        requireOk(without.status);
        CHECK_FALSE(without.interiors.has_value());
        CHECK_FALSE(fs::exists(out / "Sample_interiors.json"));
        CHECK_FALSE(fs::exists(out / "Textures" / "T_Sample_Interiors.png"));
        CHECK_FALSE(readJsonFile(without.reportFile).contains("interiors"));
    }
}

TEST_CASE("an export can tell the colour of the rooms without making pictures of them", "[core][native][export][interiors]") {
    RoomExport f("rooms-colour", closedRoom());
    ExportRequest request = f.request(ExportProfile::Unreal);
    request.settings.shaping.fakeInteriors = false;
    CHECK_FALSE(runExport(request).roomColour.has_value());
    request.settings.shaping.roomColour = true;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    CHECK_FALSE(report.kept);
    REQUIRE(report.roomColour.has_value());
    for (const double part : *report.roomColour) {
        CHECK(part > 0.0);
        CHECK(part < 1.0);
    }
    CHECK_FALSE(report.interiors.has_value());
    CHECK_FALSE(fs::exists(request.outputFolder / "Textures" / "T_Sample_Interiors.png"));
    CHECK(schemaProblem("export-report.schema.json", readJsonFile(report.reportFile)).empty());
    // An export that is kept still tells it.
    const ExportReport again = runExport(request);
    requireOk(again.status);
    CHECK(again.roomColour == report.roomColour);
}

TEST_CASE("a check only export takes no room pictures", "[core][native][export][interiors]") {
    RoomExport f("rooms-check", closedRoom());
    ExportRequest request = f.request(ExportProfile::Plain);
    request.settings.write = false;
    const ExportReport report = runExport(request);
    CHECK_FALSE(report.interiors.has_value());
    CHECK_FALSE(fs::exists(f.dir.path() / "export" / "Sample_interiors.json"));
}

TEST_CASE("a building with no room to picture says so and leaves no older atlas", "[core][native][export][interiors]") {
    RoomExport f("rooms-none", closedRoom());
    const ExportRequest request = f.request(ExportProfile::Unreal);
    requireOk(runExport(request).status);
    REQUIRE(fs::exists(request.outputFolder / "Sample_interiors.json"));

    NativeScene shed = closedRoom();
    std::erase_if(shed.instances, [](const NativeInstance& inst) { return inst.kind == "floor"; });
    requireOk(writeGlb(shed, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    const ExportReport report = runExport(request);
    requireOk(report.status);
    CHECK_FALSE(report.kept);
    REQUIRE(report.interiors.has_value());
    CHECK(report.interiors->rooms == 0);
    CHECK_FALSE(fs::exists(request.outputFolder / "Sample_interiors.json"));
    CHECK_FALSE(fs::exists(request.outputFolder / "Textures" / "T_Sample_Interiors.png"));
    const nlohmann::json written = readJsonFile(report.reportFile);
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    CHECK(written.at("interiors") == nlohmann::json{{"rooms", 0}, {"atlas", nullptr}});
    CHECK(readExportReportIn(request.outputFolder).report.interiors == report.interiors);
}

TEST_CASE("the pictures of a folder go into the atlas in name order", "[core][native][export][interiors]") {
    RoomExport f("rooms-folder", closedRoom());
    const fs::path folder = f.pictures({{"a_room.png", {200, 30, 30}}, {"b_room.png", {30, 200, 30}}, {"c_room.PNG", {30, 30, 200}}});
    std::ofstream(folder / "notes.txt") << "not a picture";
    ExportRequest request = f.request(ExportProfile::Unreal);
    request.settings.shaping.fakeInteriorsFolder = pathToUtf8(folder);
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.interiors.has_value());
    CHECK(report.interiors->rooms == 3);
    CHECK(report.interiors->columns == 3);
    CHECK(report.interiors->rows == 1);
    CHECK(report.interiors->roomSize == std::array<double, 3>{4.0, 2.7, 4.0});
    const nlohmann::json doc = readJsonFile(report.interiors->file);
    CHECK(doc.at("pictures")[2] == nlohmann::json{{"source", "folder"}, {"file", "c_room.PNG"}});
    const fs::path atlasFile = request.outputFolder / "Textures" / "T_Sample_Interiors.png";
    const cv::Mat atlas = readImage(atlasFile);
    REQUIRE(atlas.cols == 96);
    REQUIRE(atlas.rows == 32);
    // OpenCV's order: blue, green, red.
    CHECK((atlas.at<cv::Vec3b>(16, 16) == cv::Vec3b(30, 30, 200)));
    CHECK((atlas.at<cv::Vec3b>(16, 48) == cv::Vec3b(30, 200, 30)));
    CHECK((atlas.at<cv::Vec3b>(16, 80) == cv::Vec3b(200, 30, 30)));

    // An unchanged send keeps the export; another picture in the folder, or a lost atlas, makes it again.
    const ExportReport same = runExport(request);
    requireOk(same.status);
    CHECK(same.kept);
    CHECK(same.interiors == report.interiors);
    f.pictures({{"d_room.png", {90, 90, 90}}});
    const ExportReport more = runExport(request);
    requireOk(more.status);
    CHECK_FALSE(more.kept);
    REQUIRE(more.interiors.has_value());
    CHECK(more.interiors->rooms == 4);
    fs::remove(atlasFile);
    const ExportReport again = runExport(request);
    requireOk(again.status);
    CHECK_FALSE(again.kept);
    CHECK(fs::exists(atlasFile));
}

TEST_CASE("a room pictures folder that is missing, empty or broken stops the export", "[core][native][export][interiors]") {
    RoomExport f("rooms-bad", closedRoom());
    ExportRequest request = f.request(ExportProfile::Unreal);
    request.settings.shaping.fakeInteriorsFolder = pathToUtf8(f.dir.path() / "nowhere");
    CHECK(runExport(request).status.code == ErrorCode::NotFound);
    const fs::path folder = f.dir.path() / "empty";
    fs::create_directories(folder);
    request.settings.shaping.fakeInteriorsFolder = pathToUtf8(folder);
    CHECK(runExport(request).status.code == ErrorCode::NotFound);
    std::ofstream(folder / "room.png") << "not a picture";
    CHECK(runExport(request).status.code == ErrorCode::BadFile);
}
