#include "NativeTestScene.h"

#include "native/steps/GlbPictures.h"
#include "native/steps/Pictures.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

LibraryTexture saved(const fs::path& folder, const std::string& name, const std::string& role, const cv::Mat& picture)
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

cv::Mat grey(int side, int value) { return cv::Mat(side, side, CV_8UC1, cv::Scalar(value)); }

// Half of the picture hidden and half of it shown, as a cut-out has it.
cv::Mat halves(int side, int left, int right)
{
    cv::Mat out = grey(side, left);
    out.colRange(side / 2, side).setTo(cv::Scalar(right));
    return out;
}

const LibraryTexture* textureOf(const NativeMaterial& m, const std::string& role)
{
    for (const LibraryTexture& t : m.textures) {
        if (t.role == role) return &t;
    }
    return nullptr;
}

NativeMaterial catalogMaterial(const std::string& key, std::vector<LibraryTexture> textures)
{
    NativeMaterial m;
    m.key = key;
    m.slot = key;
    m.library = key;
    m.roughness = 1.0f;
    m.metallic = 0.0f;
    m.textures = std::move(textures);
    if (textureOf(m, "opacity")) m.alpha = NativeAlpha::Blend;
    m.hash = std::string(40, 'd');
    return m;
}

std::string bytesOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}

TEST_CASE("separate roughness and metallic maps become one glTF picture with 16 bits when a map has them", "[core][native][glb][pictures]") {
    TempDir dir("glbpic-mr");
    const cv::Mat metal(8, 8, CV_16UC1, cv::Scalar(40000));
    const std::vector<NativeMaterial> materials{catalogMaterial("steel", {saved(dir.path() / "maps", "rough", "roughness", grey(4, 100)),
                                                                          saved(dir.path() / "maps", "metal", "metallic", metal)})};
    std::vector<std::string> notes;
    const std::vector<NativeMaterial> made = nativeglb::glbMaterials(materials, dir.path() / "work", {}, nullptr, notes);
    CHECK(notes.empty());
    REQUIRE(made.size() == 1);
    CHECK(made[0].roughness == 1.0f);
    CHECK(made[0].metallic == 1.0f);
    CHECK_FALSE(textureOf(made[0], "roughness"));
    CHECK_FALSE(textureOf(made[0], "metallic"));
    const LibraryTexture* joined = textureOf(made[0], "metallic_roughness");
    REQUIRE(joined != nullptr);
    CHECK(joined->bits == 16);
    const cv::Mat picture = nativepictures::readPicture(joined->file);
    REQUIRE(picture.type() == CV_16UC3);
    CHECK(picture.cols == 8);
    // Blue is metallic as it was, green is roughness times 257.
    CHECK(picture.at<cv::Vec3w>(5, 5)[0] == 40000);
    CHECK(picture.at<cv::Vec3w>(5, 5)[1] == 100 * 257);
}

TEST_CASE("a grey roughness map of a material that is no metal goes into the GLB untouched", "[core][native][glb][pictures]") {
    TempDir dir("glbpic-rough");
    const LibraryTexture rough = saved(dir.path() / "maps", "rough", "roughness", grey(4, 100));
    std::vector<std::string> notes;
    const auto made = nativeglb::glbMaterials({catalogMaterial("plaster", {rough})}, dir.path() / "work", {}, nullptr, notes);
    const LibraryTexture* joined = textureOf(made[0], "metallic_roughness");
    REQUIRE(joined != nullptr);
    CHECK(joined->file == rough.file);
    CHECK(made[0].roughness == 1.0f);
    CHECK(made[0].metallic == 0.0f);
}

TEST_CASE("an opacity map becomes the alpha of the base colour and leaves the colours as they are", "[core][native][glb][pictures]") {
    TempDir dir("glbpic-alpha");
    const cv::Mat colour(8, 8, CV_8UC3, cv::Scalar(10, 100, 200));
    const LibraryTexture base = saved(dir.path() / "maps", "base", "base_color", colour);
    const auto lookOf = [&](const std::string& key, const std::string& name, const cv::Mat& opacity) {
        std::vector<std::string> notes;
        const auto made = nativeglb::glbMaterials({catalogMaterial(key, {base, saved(dir.path() / "maps", name, "opacity", opacity)})},
                                                  dir.path() / "work", {}, nullptr, notes);
        CHECK(notes.empty());
        return made[0];
    };

    const NativeMaterial grating = lookOf("grating", "holes", halves(8, 0, 255));
    CHECK(grating.alpha == NativeAlpha::Mask);
    CHECK(grating.alphaCutoff == Approx(0.5));
    CHECK_FALSE(textureOf(grating, "opacity"));
    REQUIRE(textureOf(grating, "base_color") != nullptr);
    const cv::Mat picture = nativepictures::readPicture(textureOf(grating, "base_color")->file);
    REQUIRE(picture.type() == CV_8UC4);
    CHECK((picture.at<cv::Vec4b>(2, 1) == cv::Vec4b(10, 100, 200, 0)));
    CHECK((picture.at<cv::Vec4b>(2, 6) == cv::Vec4b(10, 100, 200, 255)));

    // The same map on glass, and a map that is sheer nearly everywhere, are blended.
    CHECK(lookOf("clear_glass", "holes", halves(8, 0, 255)).alpha == NativeAlpha::Blend);
    CHECK(lookOf("voile", "sheer", halves(8, 90, 150)).alpha == NativeAlpha::Blend);

    // One value all over needs no picture.
    const NativeMaterial even = lookOf("film", "even", grey(8, 51));
    CHECK(even.alpha == NativeAlpha::Blend);
    CHECK(even.baseColour[3] == Approx(0.2));
    CHECK(textureOf(even, "base_color")->file == base.file);
    const NativeMaterial solid = lookOf("board", "solid", grey(8, 255));
    CHECK(solid.alpha == NativeAlpha::Opaque);
    CHECK(textureOf(solid, "base_color")->file == base.file);
}

TEST_CASE("the cut-out level and the blending an asset's model file names are kept", "[core][native][glb][pictures]") {
    TempDir dir("glbpic-asset");
    const LibraryTexture opacity = saved(dir.path() / "maps", "holes", "opacity", halves(8, 0, 255));
    NativeMaterial leaf = catalogMaterial("asset:plant:Leaf", {opacity});
    leaf.library.clear();
    leaf.alpha = NativeAlpha::Mask;
    leaf.alphaCutoff = 0.3f;
    NativeMaterial smoke = leaf;
    smoke.key = "asset:plant:Smoke";
    smoke.alpha = NativeAlpha::Blend;
    std::vector<std::string> notes;
    const auto made = nativeglb::glbMaterials({leaf, smoke}, dir.path() / "work", {}, nullptr, notes);
    CHECK(made[0].alpha == NativeAlpha::Mask);
    CHECK(made[0].alphaCutoff == Approx(0.3));
    CHECK(made[1].alpha == NativeAlpha::Blend);
    // Both show one picture, made once.
    CHECK(textureOf(made[0], "base_color")->file == textureOf(made[1], "base_color")->file);
}

TEST_CASE("a picture that cannot be read is named and the rest of the material stays", "[core][native][glb][pictures]") {
    TempDir dir("glbpic-broken");
    LibraryTexture rough = saved(dir.path() / "maps", "rough", "roughness", grey(4, 100));
    std::ofstream(rough.file, std::ios::binary | std::ios::trunc) << "not a picture";
    const LibraryTexture metal = saved(dir.path() / "maps", "metal", "metallic", grey(4, 255));
    std::vector<std::string> notes;
    const auto made = nativeglb::glbMaterials({catalogMaterial("steel", {rough, metal})}, dir.path() / "work", {}, nullptr, notes);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].find("rough.png") != std::string::npos);
    CHECK_FALSE(textureOf(made[0], "metallic_roughness"));
}

TEST_CASE("a plain export's GLB holds the joined pictures while Textures keeps the separate maps", "[core][native][glb][pictures][export]") {
    TempDir dir("glbpic-export");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    const cv::Mat colour(8, 8, CV_8UC3, cv::Scalar(10, 100, 200));
    NativeMaterial wall = catalogMaterial("brick_red", {saved(dir.path() / "maps", "base", "base_color", colour),
                                                        saved(dir.path() / "maps", "rough", "roughness", grey(8, 60)),
                                                        saved(dir.path() / "maps", "metal", "metallic", grey(8, 220)),
                                                        saved(dir.path() / "maps", "holes", "opacity", halves(8, 0, 255))});
    wall.slot = "wall";
    scene.materials[0] = wall;
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.force = true;

    for (const bool pack : {false, true}) {
        r.settings.shaping.packOrm = pack;
        const ExportReport report = runExport(r);
        requireOk(report.status);
        CHECK(report.embedded);
        REQUIRE_FALSE(report.formatNotes.empty());
        CHECK(report.formatNotes.front().find("inside each GLB") != std::string::npos);
        CHECK(fs::exists(report.texturesFolder / "holes.png"));
        CHECK(fs::exists(report.texturesFolder / "rough.png") == !pack);

        const std::string file = bytesOf(report.files.front());
        std::vector<std::byte> bytes(file.size());
        std::memcpy(bytes.data(), file.data(), file.size());
        const nlohmann::json json = glbJson(bytes);
        const nlohmann::json* material = nullptr;
        for (const nlohmann::json& m : json.at("materials")) {
            if (m.at("alphaMode") == "MASK") material = &m;
            else CHECK_FALSE(m.contains("alphaCutoff"));
        }
        REQUIRE(material != nullptr);
        CHECK(material->at("alphaCutoff").get<double>() == Approx(0.5));
        const nlohmann::json& pbr = material->at("pbrMetallicRoughness");
        CHECK(pbr.at("roughnessFactor").get<double>() == Approx(1.0));
        CHECK(pbr.at("metallicFactor").get<double>() == Approx(1.0));
        REQUIRE(pbr.contains("metallicRoughnessTexture"));
        for (const nlohmann::json& image : json.at("images")) CHECK(image.contains("bufferView"));

        GlbReadOptions options;
        options.imageFolder = dir.path() / (pack ? "read_packed" : "read");
        const GlbRead read = readGlb(report.files.front(), options);
        requireOk(read.status);
        for (const NativeMaterial& m : read.scene.materials) {
            if (m.alpha != NativeAlpha::Mask) continue;
            const LibraryTexture* joined = textureOf(m, "metallic_roughness");
            if (!joined) joined = textureOf(m, "orm");
            REQUIRE(joined != nullptr);
            const cv::Mat picture = nativepictures::readPicture(joined->file);
            REQUIRE(picture.type() == CV_8UC3);
            CHECK(picture.at<cv::Vec3b>(4, 4)[0] == 220);
            CHECK(picture.at<cv::Vec3b>(4, 4)[1] == 60);
        }
    }
}
