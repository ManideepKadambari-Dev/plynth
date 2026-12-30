#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_test_macros.hpp>
#include <opencv2/imgcodecs.hpp>
#include <iterator>
#include <vector>

#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

LibraryTexture picture(const fs::path& folder, const std::string& role, int width, int height, int value, int depth = CV_8U)
{
    const fs::path file = folder / (role + ".png");
    fs::create_directories(folder);
    cv::Mat image(height, width, depth == CV_16U ? CV_16UC1 : CV_8UC1, cv::Scalar(value));
    std::vector<unsigned char> encoded;
    cv::imencode(".png", image, encoded);
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.hash = role + "0123456789abcdef";
    t.hash.resize(16);
    t.width = width;
    t.height = height;
    t.bits = depth == CV_16U ? 16 : 8;
    return t;
}

}

TEST_CASE("pack ORM writes one lossless picture for a material's occlusion, roughness and metallic maps", "[core][native][export][orm][nx339]") {
    TempDir dir("orm-pack");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    NativeMaterial& wall = scene.materials[0];
    wall.textures.push_back(picture(dir.path() / "orm", "occlusion", 8, 8, 200));
    wall.textures.push_back(picture(dir.path() / "orm", "roughness", 4, 4, 100, CV_16U));
    wall.textures.back().hash = "aaaaaaaaaaaaaaaa";
    wall.textures.push_back(picture(dir.path() / "orm", "metallic", 8, 8, 50));
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.force = true;

    const ExportReport plain = runExport(r);
    requireOk(plain.status);
    CHECK_FALSE(fs::exists(plain.texturesFolder / "brick_red_ORM.png"));
    CHECK(plain.budget.ormSavedBytes == 0);

    r.settings.shaping.packOrm = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    const fs::path packed = report.texturesFolder / "brick_red_ORM.png";
    REQUIRE(fs::is_regular_file(packed));
    CHECK_FALSE(fs::exists(report.texturesFolder / "occlusion.png"));
    CHECK_FALSE(fs::exists(report.texturesFolder / "metallic.png"));
    // The widest map sets the size, a 16 bit map makes all three 16 bit, and 8 bit values become value times 257.
    const cv::Mat image = [&] {
        std::ifstream in(packed, std::ios::binary);
        const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    }();
    REQUIRE_FALSE(image.empty());
    CHECK(image.cols == 8);
    CHECK(image.rows == 8);
    CHECK(image.depth() == CV_16U);
    const cv::Vec3w pixel = image.at<cv::Vec3w>(3, 3);
    CHECK(pixel[2] == 200 * 257);
    CHECK(pixel[1] == 100);
    CHECK(pixel[0] == 50 * 257);
    CHECK(report.budget.ormSavedBytes > 0);
    CHECK(report.formatNotes.empty());
    std::ifstream in(report.materialsFile, std::ios::binary);
    const nlohmann::json materials = nlohmann::json::parse(in);
    CHECK(materials.dump().find("brick_red_ORM.png") != std::string::npos);
}
