#include "NativeTestScene.h"

#include "native/steps/Pictures.h"
#include "native/steps/TextureLimits.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_test_macros.hpp>
#include <opencv2/imgcodecs.hpp>

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using nativepictures::PictureKind;

namespace {

// Two columns of pixels side by side, one colour each, as blue, green and red.
cv::Mat stripes(int width, int height, cv::Vec3b even, cv::Vec3b odd)
{
    cv::Mat out(height, width, CV_8UC3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) out.at<cv::Vec3b>(y, x) = x % 2 == 0 ? even : odd;
    }
    return out;
}

std::string bytesOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

LibraryTexture savePicture(const fs::path& folder, const std::string& name, const std::string& role, const cv::Mat& picture)
{
    fs::create_directories(folder);
    LibraryTexture t;
    t.file = (folder / (name + ".png")).lexically_normal();
    REQUIRE(nativepictures::writePicture(t.file, picture));
    t.role = role;
    t.colourSpace = role == "base_color" ? "srgb" : "linear";
    t.hash = (name + "0123456789abcdef").substr(0, 16);
    t.width = picture.cols;
    t.height = picture.rows;
    t.bits = picture.depth() == CV_16U ? 16 : 8;
    return t;
}

// A project whose wall shows a colour map of 512 by 256 black and white stripes and whose small lamp shows one of its own.
struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene.building = "Sample";
        scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
        scene.tags = {"Plynth.Building"};
        const cv::Mat picture = stripes(512, 256, {0, 0, 0}, {255, 255, 255});
        add("brick", "Wall", "walls", "", 4.0f, savePicture(dir.path() / "maps", "brick", "base_color", picture));
        add("asset:lamp:Shade", "Shade", "item", "lamp", 0.4f, savePicture(dir.path() / "maps", "shade", "base_color", picture));
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    void add(const std::string& key, const std::string& slot, const std::string& kind, const std::string& asset, float size, LibraryTexture picture)
    {
        NativeMaterial m = plainMaterial(key, slot);
        m.textures.push_back(std::move(picture));
        m.hash = std::string(40, static_cast<char>('a' + scene.materials.size()));
        scene.materials.push_back(std::move(m));
        NativeMesh mesh = cubeMesh("SM_" + slot, size);
        mesh.submeshes = {NativeSubmesh{0, 36, slot}};
        setMeshHash(mesh);
        NativeInstance inst;
        inst.mesh = addSceneMesh(scene, std::move(mesh));
        inst.object = "f1_" + slot;
        inst.kind = kind;
        inst.id = slot;
        inst.floor = "f1";
        inst.group = asset.empty() ? "shell" : "props";
        inst.transform[12] = asset.empty() ? 0.0 : 10.0;
        if (!asset.empty()) inst.library = NativeLibrarySource{asset, "", ""};
        scene.instances.push_back(std::move(inst));
    }

    ExportReport run(bool write = true)
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        r.settings.write = write;
        const ExportReport report = runExport(r);
        requireOk(report.status);
        return report;
    }

    const ExportTextureOutput& texture(const ExportReport& report, const std::string& stem) const
    {
        for (const ExportTextureOutput& t : report.budget.textures) {
            if (t.file.rfind(stem, 0) == 0) return t;
        }
        FAIL("no texture " << stem);
        std::abort();
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

}

TEST_CASE("a picture within its limit keeps its size, and a larger one keeps its shape as near as powers of two allow", "[core][native][limits]") {
    using nativelimits::limitedSize;
    using Size = std::pair<int, int>;
    CHECK(limitedSize(1000, 600, 1024) == Size{1000, 600});
    CHECK(limitedSize(2048, 2048, 2048) == Size{2048, 2048});
    CHECK(limitedSize(4096, 4096, 2048) == Size{2048, 2048});
    CHECK(limitedSize(2048, 8192, 1024) == Size{256, 1024});
    // 2500 / 2 = 1250 is nearer to 1024 than to 2048, and 3200 / 2 = 1600 is nearer to 2048.
    CHECK(limitedSize(4096, 2500, 2048) == Size{2048, 1024});
    CHECK(limitedSize(4096, 3200, 2048) == Size{2048, 2048});
    CHECK(limitedSize(8192, 4, 128) == Size{128, 1});
}

TEST_CASE("the strictest limit of a picture's users counts, a hero surface has only the general one and a decal none", "[core][native][limits]") {
    using namespace nativelimits;
    ExportBudget budget;
    CHECK_FALSE(hasLimits(budget));
    Usage door;
    door.decal = false;
    door.small = false;
    door.kinds = {"door"};
    CHECK_FALSE(limitFor(door, budget).has_value());

    budget.textureSize = 4096;
    budget.smallItemTextureSize = 1024;
    budget.partTextures.sizes = {{"door", 2048}, {"window", 512}};
    CHECK(hasLimits(budget));
    CHECK(limitFor(door, budget) == 2048);
    Usage both = door;
    both.kinds.insert("window");
    CHECK(limitFor(both, budget) == 2048);
    CHECK(reportedKind(both, budget.partTextures) == "door");
    both.kinds.insert("stair");
    CHECK(limitFor(both, budget) == 4096);
    Usage wall = door;
    wall.shell = true;
    CHECK(limitFor(wall, budget) == 4096);
    Usage small = door;
    small.small = true;
    CHECK(limitFor(small, budget) == 1024);
    small.hero = true;
    CHECK(limitFor(small, budget) == 4096);
    Usage decal;
    decal.kinds = {"part"};
    CHECK_FALSE(limitFor(decal, budget).has_value());
    CHECK(limitFor(together(decal, door), budget) == 2048);
    CHECK(partKindOf("walls").empty());
    CHECK(partKindOf("item") == "item");
    CHECK(partKindOf("trim") == "part");
}

TEST_CASE("colours are mixed as light, plain values as they are and normals stay one long", "[core][native][limits]") {
    using nativepictures::resized;
    const cv::Mat blackWhite = stripes(8, 8, {0, 0, 0}, {255, 255, 255});
    // Half the light is 0.5 linear, which sRGB writes as 0.7354, 188 of 255.
    CHECK((resized(blackWhite, 4, 4, PictureKind::Colour).at<cv::Vec3b>(1, 1) == cv::Vec3b(188, 188, 188)));
    CHECK((resized(blackWhite, 4, 4, PictureKind::Data).at<cv::Vec3b>(1, 1) == cv::Vec3b(128, 128, 128)));

    // Directions leaning 45 degrees left and right give one straight up, not a short one: the plain mean of the blue
    // channel would be 218.
    const cv::Mat leaning = stripes(8, 8, {218, 128, 37}, {218, 128, 218});
    const cv::Vec3b up = resized(leaning, 4, 4, PictureKind::Normal).at<cv::Vec3b>(2, 2);
    CHECK(up[0] >= 254);
    CHECK(std::abs(up[1] - 128) <= 1);
    CHECK(std::abs(up[2] - 128) <= 1);

    // One colour comes back as it was, with 8 and with 16 bits and with an alpha.
    const cv::Mat flat(16, 16, CV_8UC4, cv::Scalar(10, 100, 200, 77));
    CHECK((resized(flat, 4, 8, PictureKind::Colour).at<cv::Vec4b>(3, 3) == cv::Vec4b(10, 100, 200, 77)));
    const cv::Mat deep(16, 16, CV_16UC1, cv::Scalar(12345));
    CHECK(resized(deep, 4, 4, PictureKind::Data).at<std::uint16_t>(2, 2) == 12345);
}

TEST_CASE("an export with no limit copies every texture byte for byte", "[core][native][limits][export]") {
    Fixture f("limits-none");
    const ExportReport report = f.run();
    CHECK(bytesOf(report.texturesFolder / "brick.png") == bytesOf(f.dir.path() / "maps" / "brick.png"));
    CHECK(bytesOf(report.texturesFolder / "shade.png") == bytesOf(f.dir.path() / "maps" / "shade.png"));
    CHECK_FALSE(fs::exists(buildFolder(f.dir.path()) / std::string(kExportWorkFolder) / "limits"));
}

TEST_CASE("an export writes textures no larger than the project's limits and keeps the library's own files", "[core][native][limits][export]") {
    Fixture f("limits-set");
    const std::string before = bytesOf(f.dir.path() / "maps" / "brick.png");
    f.project.settings.budget.textureSize = 256;
    f.project.settings.budget.smallItemTextureSize = 128;
    const ExportReport report = f.run();
    const cv::Mat brick = nativepictures::readPicture(report.texturesFolder / "brick.png");
    REQUIRE_FALSE(brick.empty());
    CHECK(brick.cols == 256);
    CHECK(brick.rows == 128);
    CHECK((brick.at<cv::Vec3b>(5, 5) == cv::Vec3b(188, 188, 188)));
    const cv::Mat shade = nativepictures::readPicture(report.texturesFolder / "shade.png");
    REQUIRE_FALSE(shade.empty());
    CHECK(shade.cols == 128);
    CHECK(shade.rows == 64);
    CHECK(bytesOf(f.dir.path() / "maps" / "brick.png") == before);
    CHECK(f.texture(report, "brick").sourceWidth == 512);
    CHECK(f.texture(report, "brick").width == 256);
    CHECK(reducedTextures(report.budget).size() == 2);

    // The next export takes the smaller picture it made before.
    std::vector<fs::path> made;
    for (const auto& entry : fs::recursive_directory_iterator(buildFolder(f.dir.path()) / std::string(kExportWorkFolder) / "limits")) {
        if (entry.is_regular_file()) made.push_back(entry.path());
    }
    REQUIRE(made.size() == 2);
    const auto written = fs::last_write_time(made[0]);
    f.run();
    CHECK(fs::last_write_time(made[0]) == written);
}

TEST_CASE("a part size limits only what that kind of part shows, and a check says what the export would write", "[core][native][limits][export]") {
    Fixture f("limits-part");
    f.project.settings.budget.partTextures.sizes = {{"item", 128}};
    f.project.settings.budget.partTextures.streaming = true;
    const ExportReport check = f.run(false);
    CHECK(f.texture(check, "shade").width == 128);
    CHECK(f.texture(check, "shade").sourceWidth == 512);
    const ExportReport report = f.run();
    CHECK(f.texture(report, "shade").width == 128);
    CHECK(f.texture(report, "shade").partKind == "item");
    CHECK(f.texture(report, "brick").width == 512);
    CHECK(f.texture(report, "brick").partKind.empty());
    CHECK(bytesOf(report.texturesFolder / "brick.png") == bytesOf(f.dir.path() / "maps" / "brick.png"));
}
