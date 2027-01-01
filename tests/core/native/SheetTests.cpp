#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include "native/steps/Sheets.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <fstream>
#include <iterator>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

// A flat picture of one colour written as a PNG, with 8 or 16 bits and three channels.
LibraryTexture picture(const fs::path& folder, const std::string& name, const std::string& role, int width, int height, cv::Scalar colour, int depth = CV_8U)
{
    fs::create_directories(folder);
    const fs::path file = folder / (name + ".png");
    cv::Mat image(height, width, depth == CV_16U ? CV_16UC3 : CV_8UC3, colour);
    std::vector<unsigned char> encoded;
    cv::imencode(".png", image, encoded);
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.hash = (name + "0123456789abcdef").substr(0, 16);
    t.width = width;
    t.height = height;
    t.bits = depth == CV_16U ? 16 : 8;
    t.colourSpace = role == "base_color" ? "srgb" : "linear";
    return t;
}

// A square standing in the XZ plane, facing -Y, with the UVs of the whole picture.
NativeMesh quad(const std::string& name, const std::string& slot, float size, float vLow = 0.0f, float vHigh = 1.0f, float uHigh = 1.0f)
{
    NativeMesh mesh;
    mesh.name = name;
    mesh.positions = {Float3{0, 0, 0}, Float3{size, 0, 0}, Float3{size, 0, size}, Float3{0, 0, size}};
    mesh.normals.assign(4, Float3{0, -1, 0});
    mesh.uvs.push_back({Float2{0, vLow}, Float2{uHigh, vLow}, Float2{uHigh, vHigh}, Float2{0, vHigh}});
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.submeshes.push_back(NativeSubmesh{0, 6, slot});
    setMeshHash(mesh);
    return mesh;
}

NativeMaterial materialWith(const std::string& key, LibraryTexture texture, char hashDigit)
{
    NativeMaterial m = plainMaterial(key, key);
    m.textures.push_back(std::move(texture));
    m.hash = std::string(40, hashDigit);
    return m;
}

struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Pieces";
        scene.building = "Pieces";
        scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
        scene.tags = {"Plynth.Building"};
    }

    // Puts a library part of the given size in the scene with its own material and picture.
    void addPart(const std::string& asset, float size, cv::Scalar colour, int depth = CV_8U, int side = 60)
    {
        const std::string key = "asset:" + asset + ":paint";
        scene.materials.push_back(materialWith(key, picture(dir.path() / "pictures", asset, "base_color", side, side, colour, depth), static_cast<char>('a' + scene.materials.size())));
        NativeInstance inst;
        inst.mesh = addSceneMesh(scene, quad("SM_" + asset, key, size));
        inst.object = "f1_" + asset;
        inst.kind = "item";
        inst.id = asset;
        inst.floor = "f1";
        inst.group = "props";
        inst.library = NativeLibrarySource{asset, "", asset + "key"};
        scene.instances.push_back(inst);
    }

    // Puts a trim strip in the scene with its own material and a picture of the given size; the strip shows the rows from v0 to v1.
    void addTrim(const std::string& name, const std::string& slot, int width, int height, cv::Scalar colour, float v0, float v1)
    {
        scene.materials.push_back(materialWith(slot, picture(dir.path() / "pictures", name, "base_color", width, height, colour), static_cast<char>('k' + scene.materials.size())));
        NativeInstance inst;
        inst.mesh = addSceneMesh(scene, quad("SM_" + name, slot, 2.0f, v0, v1, 3.0f));
        inst.object = "f1_" + name;
        inst.kind = "trim";
        inst.id = name;
        inst.floor = "f1";
        inst.group = "shell";
        scene.instances.push_back(inst);
    }

    void write()
    {
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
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

cv::Mat readPicture(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
}

// The mesh of an exported object, read back from the export's files.
std::optional<NativeMesh> exportedMesh(const ExportReport& report, const std::string& object)
{
    for (const fs::path& file : report.files) {
        const GlbRead read = readGlb(file);
        if (!read.status.ok()) continue;
        for (const NativeInstance& inst : read.scene.instances) {
            if (inst.object == object) return read.scene.meshes[inst.mesh];
        }
    }
    return std::nullopt;
}

}

TEST_CASE("page sizes are powers of two and shelves keep every rectangle whole", "[core][native][sheets][nx339]") {
    using namespace nativesheets;
    CHECK(pow2Up(0) == 1);
    CHECK(pow2Up(1) == 1);
    CHECK(pow2Up(65) == 128);
    CHECK(pow2Up(64) == 64);

    const std::vector<AtlasPage> one = packRects({{"a", 64, 64}, {"b", 64, 64}});
    REQUIRE(one.size() == 1);
    CHECK(one[0].width == 128);
    CHECK(one[0].height == 64);
    CHECK(one[0].places.at("a") == std::pair<int, int>{0, 0});
    CHECK(one[0].places.at("b") == std::pair<int, int>{64, 0});

    // A rectangle past the limit of a page gets a page of its own size, and the rest start another page.
    const std::vector<AtlasPage> many = packRects({{"a", 100, 100}, {"b", 100, 100}, {"c", 100, 100}}, 128);
    CHECK(many.size() == 3);
    const std::vector<AtlasPage> huge = packRects({{"big", 300, 300}, {"a", 20, 20}}, 128);
    REQUIRE(huge.size() == 2);
    CHECK(huge[0].width >= 300);
    CHECK(huge[0].places.count("big") == 1);
    CHECK(huge[1].places.count("a") == 1);

    const std::vector<SheetPage> sheets = stackRows({{"a", 0, 16}, {"b", 0, 16}, {"c", 0, 40}}, 64);
    REQUIRE(sheets.size() == 2);
    CHECK(sheets[0].places.at("c") == 0);
    CHECK(sheets[0].places.at("a") == 40);
    CHECK(sheets[0].height == 64);
    CHECK(sheets[1].places.at("b") == 0);
    CHECK(sheets[1].height == 16);
}

TEST_CASE("a trim band holds the rows its faces use and never more than one copy of the picture", "[core][native][sheets][nx339]") {
    using namespace nativesheets;
    const auto band = trimBand(0.25, 0.5, 32);
    REQUIRE(band.has_value());
    CHECK(band->first == 8);
    CHECK(band->second == 8);
    CHECK_FALSE(trimBand(0.0, 1.5, 32).has_value());
    CHECK(trimBand(0.0, 1.0, 32)->second == 32);
    CHECK(trimBand(0.5, 0.5, 32)->second == 1);
}

TEST_CASE("atlas and trim UVs land on the same texel a picture's own UV did", "[core][native][sheets][nx339]") {
    using namespace nativesheets;
    // A 60 by 60 picture at (64, 0) of a 128 by 64 page with 2 pixels of padding: its centre is the page's pixel (96, 32).
    const auto centre = atlasUv(0.5f, 0.5f, 0, 0, 60, 60, 64, 0, 2, 128, 64);
    CHECK(centre.first == Approx(96.0 / 128.0));
    CHECK(centre.second == Approx(32.0 / 64.0));
    // A UV a whole number off moves back first; one outside the picture is held at its edge.
    const auto moved = atlasUv(2.5f, -0.5f, 2, -1, 60, 60, 0, 0, 2, 128, 64);
    CHECK(moved.first == Approx((2 + 30.0) / 128.0));
    CHECK(moved.second == Approx((2 + 30.0) / 64.0));
    const auto held = atlasUv(1.3f, 0.0f, 0, 0, 60, 60, 0, 0, 2, 128, 64);
    CHECK(held.first == Approx(62.0 / 128.0));
    // A trim keeps U; V moves into the band at place 16 of a sheet 64 rows high, first row 8, 4 pad rows.
    const auto trim = trimUv(2.75f, 0.5f, 0, 32, 8, 16, 64, 4);
    CHECK(trim.first == Approx(2.75));
    CHECK(trim.second == Approx((16 + 4 + 16 - 8) / 64.0));
}

TEST_CASE("the atlas puts small library parts on one page without changing a pixel", "[core][native][sheets][export][nx339]") {
    Fixture f("sheets-atlas");
    f.addPart("chair_a", 0.4f, cv::Scalar(0, 0, 200));
    f.addPart("chair_b", 0.4f, cv::Scalar(200, 0, 0), CV_16U);
    f.write();

    const ExportReport plain = runExport(f.request());
    requireOk(plain.status);
    CHECK_FALSE(plain.budget.sheets.contains("atlas"));

    ExportRequest r = f.request();
    r.settings.shaping.atlas = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    REQUIRE(report.budget.sheets.contains("atlas"));
    const auto& atlas = report.budget.sheets.at("atlas");
    REQUIRE(atlas.at("pages").size() == 1);
    CHECK(atlas.at("pages")[0].at("width") == 128);
    CHECK(atlas.at("pages")[0].at("height") == 64);
    CHECK(atlas.at("materials_before") == 2);
    CHECK(atlas.at("materials_after") == 1);
    CHECK(atlas.at("pictures_before") == 2);
    CHECK(atlas.at("pictures_after") == 1);

    // One page of 16 bits holds both pictures, the 8 bit one scaled by 257, each at its own size.
    const cv::Mat page = readPicture(report.texturesFolder / "atlas1_base_color.png");
    REQUIRE_FALSE(page.empty());
    CHECK(page.cols == 128);
    CHECK(page.rows == 64);
    CHECK(page.depth() == CV_16U);
    const cv::Vec3w a = page.at<cv::Vec3w>(2 + 30, 2 + 30);
    CHECK(a[2] == 200 * 257);
    CHECK(a[0] == 0);
    const cv::Vec3w b = page.at<cv::Vec3w>(2 + 30, 64 + 2 + 30);
    CHECK(b[0] == 200);
    CHECK(b[2] == 0);
    CHECK_FALSE(fs::exists(report.texturesFolder / "chair_a.png"));

    // The UVs of each part moved with its picture.
    const auto first = exportedMesh(report, "f1_chair_a");
    const auto second = exportedMesh(report, "f1_chair_b");
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->submeshes.size() == 1);
    CHECK(first->submeshes[0].slot == second->submeshes[0].slot);
    CHECK(first->uvs[0][1].x == Approx(62.0 / 128.0).margin(1e-6));
    CHECK(first->uvs[0][1].y == Approx(2.0 / 64.0).margin(1e-6));
    CHECK(second->uvs[0][2].x == Approx(126.0 / 128.0).margin(1e-6));
    CHECK(second->uvs[0][2].y == Approx(62.0 / 64.0).margin(1e-6));
    std::ifstream in(report.materialsFile, std::ios::binary);
    const std::string materials((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(materials.find("atlas1_base_color.png") != std::string::npos);
    CHECK(materials.find("chair_b") == std::string::npos);
    CHECK(schemaProblemForText("export-materials.schema.json", materials) == "");
    const nlohmann::json listed = nlohmann::json::parse(materials).at("materials");
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].at("asset") == "chair_a");
    CHECK(listed[0].at("material").is_null());
    CHECK(listed[0].at("textures").at("base_color") == "Textures/atlas1_base_color.png");
}

TEST_CASE("the atlas takes parts whose placements name their materials, as every build writes them", "[core][native][sheets][export]") {
    Fixture f("sheets-atlas-named");
    f.addPart("chair_a", 0.4f, cv::Scalar(0, 0, 200));
    f.addPart("chair_b", 0.4f, cv::Scalar(200, 0, 0));
    f.scene.instances[0].materials = {"asset:chair_a:paint"};
    f.scene.instances[1].materials = {"asset:chair_b:paint"};
    NativeInstance again = f.scene.instances[1];
    again.object = "f1_chair_b_2";
    again.transform[12] = 2.0;
    f.scene.instances.push_back(again);
    f.write();
    ExportRequest r = f.request();
    r.settings.shaping.atlas = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    const auto& atlas = report.budget.sheets.at("atlas");
    REQUIRE(atlas.at("pages").size() == 1);
    CHECK(atlas.at("materials_before") == 2);
    CHECK(atlas.at("materials_after") == 1);
    // Every placement now shows the one material that holds the page.
    const auto first = exportedMesh(report, "f1_chair_a");
    const auto second = exportedMesh(report, "f1_chair_b_2");
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->submeshes[0].slot == "asset:chair_a:paint");
    CHECK(second->submeshes[0].slot == "asset:chair_a:paint");

    // A part that shows another material on one of its placements keeps its pictures apart.
    f.scene.instances[2].materials = {"asset:chair_a:paint"};
    f.write();
    const ExportReport mixed = runExport(r);
    requireOk(mixed.status);
    CHECK(mixed.budget.sheets.at("atlas").at("pages").empty());
}

TEST_CASE("a plain export lists library materials and gives their pictures names any reader takes", "[core][native][export][materials]") {
    Fixture f("sheets-asset-names");
    f.addPart("chair a", 0.4f, cv::Scalar(0, 0, 200));
    f.scene.materials[0].key = "asset:chair_a:Oak Wood";
    f.scene.materials[0].textures[0].hash = "0123456789abcdef";
    f.scene.materials[0].slot = "Oak_Wood";
    f.scene.meshes[0].submeshes[0].slot = "Oak_Wood";
    setMeshHash(f.scene.meshes[0]);
    f.write();
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    CHECK(fs::is_regular_file(report.texturesFolder / "chair_a.png"));
    const std::string text = readTextFile(report.materialsFile);
    CHECK(schemaProblemForText("export-materials.schema.json", text) == "");
    const nlohmann::json file = nlohmann::json::parse(text);
    REQUIRE(file.at("materials").size() == 1);
    CHECK(file.at("materials")[0].at("key") == "asset_chair_a_Oak_Wood");
    CHECK(file.at("materials")[0].at("asset") == "chair_a");
    CHECK(file.at("materials")[0].at("textures").at("base_color") == "Textures/chair_a.png");
    REQUIRE(file.at("slots").size() == 1);
    CHECK(file.at("slots")[0].at("slot") == "Oak_Wood");
}

TEST_CASE("the atlas leaves a part that is big, shared with other things or whose page would cost memory", "[core][native][sheets][export][nx339]") {
    Fixture f("sheets-atlas-skips");
    f.addPart("small_a", 0.4f, cv::Scalar(10, 20, 30));
    f.addPart("small_b", 0.4f, cv::Scalar(30, 20, 10));
    f.addPart("sofa", 2.0f, cv::Scalar(1, 2, 3));
    f.addPart("power_two", 0.3f, cv::Scalar(5, 5, 5), CV_8U, 64);
    f.addPart("power_two_b", 0.3f, cv::Scalar(6, 6, 6), CV_8U, 64);
    f.scene.materials[3].roughness = 0.1f;
    f.scene.materials[4].roughness = 0.1f;
    f.write();
    ExportRequest r = f.request();
    r.settings.shaping.atlas = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    const auto& atlas = report.budget.sheets.at("atlas");
    REQUIRE(atlas.at("pages").size() == 1);
    CHECK(atlas.at("pages")[0].at("members") == nlohmann::ordered_json::array({"asset:small_a:paint", "asset:small_b:paint"}));
    // 64 by 64 pictures with their padding would cost more than they do apart, so they stay separate. The sofa is not small.
    bool memory = false;
    for (const auto& s : atlas.at("skipped")) {
        if (s.at("material") == "asset:power_two:paint") memory = s.at("reason").get<std::string>().find("more memory") != std::string::npos;
    }
    CHECK(memory);
    for (const auto& s : atlas.at("skipped")) CHECK(s.at("material") != "asset:sofa:paint");
    CHECK(fs::exists(report.texturesFolder / "sofa.png"));
    CHECK(fs::exists(report.texturesFolder / "power_two.png"));
}

TEST_CASE("trim sheets stack the rows of trims of one width and keep U as it was", "[core][native][sheets][export][nx339]") {
    Fixture f("sheets-trim");
    f.addTrim("skirt_a", "trim_a", 16, 32, cv::Scalar(0, 0, 200), 0.0f, 0.25f);
    f.addTrim("skirt_b", "trim_b", 16, 32, cv::Scalar(200, 0, 0), 0.5f, 0.75f);
    f.addTrim("wide", "trim_wide", 32, 32, cv::Scalar(0, 200, 0), 0.0f, 0.25f);
    f.write();

    ExportRequest r = f.request();
    r.settings.shaping.trimSheet = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    REQUIRE(report.budget.sheets.contains("trim_sheet"));
    const auto& sheet = report.budget.sheets.at("trim_sheet");
    REQUIRE(sheet.at("pages").size() == 1);
    CHECK(sheet.at("pages")[0].at("members") == nlohmann::ordered_json::array({"trim_a", "trim_b"}));
    CHECK(sheet.at("pages")[0].at("width") == 16);
    CHECK(sheet.at("pages")[0].at("height") == 32);
    CHECK(sheet.at("materials_before") == 3);
    CHECK(sheet.at("materials_after") == 2);

    const cv::Mat page = readPicture(report.texturesFolder / "trim1_base_color.png");
    REQUIRE_FALSE(page.empty());
    CHECK(page.cols == 16);
    CHECK(page.rows == 32);
    // Both bands are 8 rows with 4 rows of padding; the taller shared sheet holds both colours.
    bool red = false, blue = false;
    for (int y = 0; y < page.rows; ++y) {
        const cv::Vec3b p = page.at<cv::Vec3b>(y, 3);
        if (p == cv::Vec3b(0, 0, 200)) red = true;
        if (p == cv::Vec3b(200, 0, 0)) blue = true;
    }
    CHECK(red);
    CHECK(blue);

    const auto a = exportedMesh(report, "f1_skirt_a");
    const auto b = exportedMesh(report, "f1_skirt_b");
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    CHECK(a->uvs[0][1].x == Approx(3.0).margin(1e-6));
    // The strip's V range 0 to 0.25 is the picture's rows 0 to 8, so it maps to the band's 8 rows.
    const float spanA = a->uvs[0][2].y - a->uvs[0][1].y;
    CHECK(spanA == Approx(8.0 / 32.0).margin(1e-6));
    CHECK(a->uvs[0][2].y != b->uvs[0][2].y);
    CHECK(a->submeshes[0].slot == b->submeshes[0].slot);
    CHECK(fs::exists(report.texturesFolder / "wide.png"));
}

TEST_CASE("an atlas page is made again only when a picture or the members of the page changed", "[core][native][sheets][export][kept]") {
    Fixture f("sheets-kept");
    f.addPart("chair_a", 0.4f, cv::Scalar(0, 0, 200));
    f.addPart("chair_b", 0.4f, cv::Scalar(200, 0, 0));
    f.write();
    const fs::path work = buildFolder(f.dir.path()) / std::string(kExportWorkFolder);
    const fs::path page = work / "sheets" / "atlas1_base_color.png";
    const auto run = [&] {
        fs::remove(buildFolder(f.dir.path()) / "export_stamp.txt");
        ExportRequest r = f.request();
        r.settings.shaping.atlas = true;
        const ExportReport report = runExport(r);
        requireOk(report.status);
    };
    run();
    REQUIRE(fs::exists(page));
    const auto written = fs::last_write_time(page);
    run();
    CHECK(fs::last_write_time(page) == written);
    const cv::Mat before = readPicture(page);

    SECTION("a changed picture") {
        picture(f.dir.path() / "pictures", "chair_b", "base_color", 60, 60, cv::Scalar(0, 200, 0));
        run();
        CHECK(cv::norm(readPicture(page), before, cv::NORM_INF) > 0.0);
    }
    SECTION("more members") {
        f.addPart("chair_c", 0.4f, cv::Scalar(0, 90, 90));
        f.addPart("chair_d", 0.4f, cv::Scalar(90, 90, 0));
        f.write();
        run();
        CHECK(fs::last_write_time(page) != written);
    }
    SECTION("damaged records") {
        for (const char* name : {"atlas_pages.bin", "atlas_pictures.bin"}) {
            REQUIRE(fs::exists(work / "kept" / name));
            std::ofstream(work / "kept" / name, std::ios::binary) << "broken";
        }
        run();
        CHECK(cv::norm(readPicture(page), before, cv::NORM_INF) == 0.0);
    }
}

TEST_CASE("the shared options file switches the atlas and the trim sheets on", "[core][native][sheets][export][nx339]") {
    Fixture f("sheets-shared");
    f.addPart("chair_a", 0.4f, cv::Scalar(0, 0, 200));
    f.addPart("chair_b", 0.4f, cv::Scalar(200, 0, 0));
    f.write();
    ExportOptions options;
    options.shared.atlas = true;
    options.shared.trimSheets = true;
    requireOk(writeExportOptions(f.dir.path(), options));
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    CHECK(report.budget.sheets.contains("atlas"));
    CHECK(report.budget.sheets.contains("trim_sheet"));
    CHECK(report.budget.sheets.at("trim_sheet").at("pages").empty());
}

TEST_CASE("a part placed with another material is not moved", "[core][native][sheets][export][nx339]") {
    Fixture f("sheets-override");
    f.addPart("chair_a", 0.4f, cv::Scalar(0, 0, 200));
    f.addPart("chair_b", 0.4f, cv::Scalar(200, 0, 0));
    f.scene.instances[1].materials = {"asset:chair_a:paint"};
    f.write();
    ExportRequest r = f.request();
    r.settings.shaping.atlas = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK(report.budget.sheets.at("atlas").at("pages").empty());
    CHECK(fs::exists(report.texturesFolder / "chair_a.png"));
}
