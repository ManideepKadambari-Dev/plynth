#include "NativeTestScene.h"

#include "native/GlbInternal.h"
#include "native/KeptWork.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_test_macros.hpp>
#include <opencv2/imgcodecs.hpp>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The whole content of a file.
std::string contentOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Puts a text in a file.
void putText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// Changes the last byte of a file, as a bad disk would.
void damage(const fs::path& file)
{
    std::string bytes = contentOf(file);
    REQUIRE_FALSE(bytes.empty());
    bytes[bytes.size() - 1] = static_cast<char>(bytes[bytes.size() - 1] ^ 0x55);
    putText(file, bytes);
}

// A picture of one colour saved as a PNG.
LibraryTexture picture(const fs::path& file, const std::string& role, int side, cv::Scalar colour, int type)
{
    fs::create_directories(file.parent_path());
    std::vector<unsigned char> encoded;
    cv::imencode(".png", cv::Mat(side, side, type, colour), encoded);
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.width = side;
    t.height = side;
    t.bits = 8;
    t.colourSpace = role == "base_color" ? "srgb" : "linear";
    return t;
}

// A built project of three walls and a door whose wall material has a colour, a roughness and a metallic picture.
struct Built {
    explicit Built(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene = sampleScene(dir.path());
        scene.instances[2].library.reset();
        scene.instances[0].kind = "walls";
        scene.instances[1].kind = "walls";
        scene.instances[1].interior = false;
        NativeMaterial& wall = scene.materials[0];
        wall.textures.clear();
        wall.textures.push_back(picture(dir.path() / "maps" / "colour.png", "base_color", 16, cv::Scalar(20, 60, 200), CV_8UC3));
        wall.textures.push_back(picture(dir.path() / "maps" / "rough.png", "roughness", 16, cv::Scalar(90), CV_8UC1));
        wall.textures.push_back(picture(dir.path() / "maps" / "metal.png", "metallic", 16, cv::Scalar(10), CV_8UC1));
        write();
    }

    // Writes the scene as the last build's result.
    void write() const
    {
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    // Exports again even when nothing changed, with everything earlier exports kept still there.
    ExportReport run(bool link = false) const
    {
        fs::remove(buildFolder(dir.path()) / "export_stamp.txt");
        fs::remove(dir.path() / "link" / "export_stamp.txt");
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        r.settings.shaping.packOrm = true;
        r.settings.shaping.bakeWear = true;
        if (link) {
            r.settings.profile = ExportProfile::Unreal;
            r.outputFolder = dir.path() / "link";
            r.project.settings.budget.farProxy.chosen = true;
            r.project.settings.budget.farProxy.enabled = true;
            r.project.settings.budget.farProxy.textureSize = 128;
        }
        ExportReport report = runExport(r);
        requireOk(report.status);
        return report;
    }

    fs::path work() const { return buildFolder(dir.path()) / std::string(kExportWorkFolder); }
    fs::path kept(const std::string& name) const { return work() / "kept" / name; }
    fs::path orm() const { return work() / "orm" / "brick_red_ORM.png"; }

    TempDir dir;
    Project project;
    NativeScene scene;
};

}

TEST_CASE("kept bytes come back only for their key and only whole", "[core][native][kept]") {
    TempDir dir("kept-bytes");
    const fs::path file = dir.path() / "deep" / "one.bin";
    CHECK_FALSE(keptwork::readKept(file, "key"));
    keptwork::writeKept(file, "key", "some bytes");
    REQUIRE(keptwork::readKept(file, "key"));
    CHECK(*keptwork::readKept(file, "key") == "some bytes");
    CHECK_FALSE(keptwork::readKept(file, "another key"));
    damage(file);
    CHECK_FALSE(keptwork::readKept(file, "key"));
    putText(file, "short");
    CHECK_FALSE(keptwork::readKept(file, "key"));
    keptwork::writeKept({}, "key", "nowhere");
    CHECK_FALSE(keptwork::readKept({}, "key"));
}

TEST_CASE("records are given back for the same inputs and dropped when nobody asks", "[core][native][kept]") {
    TempDir dir("kept-records");
    const fs::path file = dir.path() / "records.bin";
    {
        keptwork::Records records(file);
        records.put("a", "one", 1);
        records.put("b", "two", "text");
        records.save();
    }
    {
        keptwork::Records records(file);
        CHECK(records.all().size() == 2);
        REQUIRE(records.find("a", "one").has_value());
        CHECK(records.find("a", "one")->get<int>() == 1);
        CHECK_FALSE(records.find("b", "changed").has_value());
        records.put("c", "three", 3);
        records.save();
    }
    {
        keptwork::Records records(file);
        CHECK(records.find("a", "one").has_value());
        CHECK_FALSE(records.find("b", "two").has_value());
        CHECK(records.find("c", "three").has_value());
    }
    damage(file);
    keptwork::Records records(file);
    CHECK(records.all().empty());
}

TEST_CASE("packed values come out in their order and a short text is noticed", "[core][native][kept]") {
    keptwork::Packer out;
    out.value(7);
    out.list(std::vector<float>{1.5f, 2.5f});
    out.text("end");
    keptwork::Unpacker in(out.bytes);
    CHECK(in.value<int>() == 7);
    CHECK(in.list<float>() == std::vector<float>{1.5f, 2.5f});
    CHECK(in.text() == "end");
    CHECK(in.finished());
    keptwork::Unpacker cut(std::string_view(out.bytes).substr(0, out.bytes.size() - 1));
    (void)cut.value<int>();
    (void)cut.list<float>();
    CHECK(cut.text().empty());
    CHECK_FALSE(cut.good);
}

TEST_CASE("the mark of a file changes when it is written again", "[core][native][kept]") {
    TempDir dir("kept-mark");
    const fs::path file = dir.path() / "a.txt";
    CHECK(keptwork::markText(keptwork::markOf(file)) == "missing");
    putText(file, "one");
    const std::string before = keptwork::fileText(file);
    CHECK(keptwork::fileText(file) == before);
    putText(file, "three");
    CHECK(keptwork::fileText(file) != before);
}

TEST_CASE("the planned size of a mesh file is the size of the file", "[core][native][glb][kept]") {
    TempDir dir("kept-plan");
    NativeMesh mesh = cubeMesh("SM_Cube", 2.0f);
    mesh.colours.assign(mesh.positions.size(), Float4{1.0f, 0.5f, 1.0f, 1.0f});
    setMeshHash(mesh);
    std::uint64_t size = 0;
    const GlbMeshFile planned = glbi::planMeshGlb(mesh, size);
    requireOk(planned.status);
    const GlbMeshFile written = writeMeshGlb(mesh, dir.path() / "cube.glb");
    requireOk(written.status);
    CHECK(fs::file_size(dir.path() / "cube.glb") == size);
    CHECK(planned.streams == written.streams);
}

TEST_CASE("a texture file is hashed when it has no known hash and the hash is noted", "[core][native][glb][kept]") {
    Built b("kept-hashes");
    const fs::path glb = buildFolder(b.dir.path()) / std::string(kBuildGlbFileName);
    std::map<std::string, std::string> made;
    const GlbRead first = glbi::readGlbNotingHashes(glb, {}, made);
    requireOk(first.status);
    CHECK(made.size() == 3);
    std::map<std::string, std::string> again;
    GlbReadOptions options;
    options.textureHashes = &made;
    const GlbRead second = glbi::readGlbNotingHashes(glb, options, again);
    requireOk(second.status);
    CHECK(again.empty());
    REQUIRE(second.scene.materials.size() == first.scene.materials.size());
    for (std::size_t i = 0; i < first.scene.materials[0].textures.size(); ++i) {
        CHECK(first.scene.materials[0].textures[i].hash.size() == 16);
        CHECK(second.scene.materials[0].textures[i].hash == first.scene.materials[0].textures[i].hash);
    }
}

TEST_CASE("a changed picture reaches an export that kept the hash of the old one", "[core][native][export][kept]") {
    Built b("kept-changed-picture");
    b.run();
    REQUIRE(fs::exists(b.kept("texture_hashes.bin")));
    picture(b.dir.path() / "maps" / "colour.png", "base_color", 16, cv::Scalar(200, 10, 10), CV_8UC3);
    const ExportReport report = b.run();
    CHECK(contentOf(report.texturesFolder / "colour.png") == contentOf(b.dir.path() / "maps" / "colour.png"));
}

TEST_CASE("a packed picture is made again only when something it is made from changed", "[core][native][export][orm][kept]") {
    Built b("kept-orm");
    const ExportReport first = b.run();
    REQUIRE(fs::exists(b.orm()));
    const std::string bytes = contentOf(b.orm());
    const auto written = fs::last_write_time(b.orm());

    const ExportReport same = b.run();
    CHECK(fs::last_write_time(b.orm()) == written);
    CHECK(same.budget.ormSavedBytes == first.budget.ormSavedBytes);
    CHECK(contentOf(same.texturesFolder / "brick_red_ORM.png") == bytes);

    SECTION("a source picture changed") {
        picture(b.dir.path() / "maps" / "rough.png", "roughness", 16, cv::Scalar(200), CV_8UC1);
        b.run();
        CHECK(contentOf(b.orm()) != bytes);
    }
    SECTION("a map was added") {
        b.scene.materials[0].textures.push_back(picture(b.dir.path() / "maps" / "shade.png", "occlusion", 16, cv::Scalar(128), CV_8UC1));
        b.write();
        b.run();
        CHECK(contentOf(b.orm()) != bytes);
    }
    SECTION("the packed picture itself was touched") {
        putText(b.orm(), "broken");
        b.run();
        CHECK(contentOf(b.orm()) == bytes);
    }
    SECTION("the record is damaged") {
        damage(b.kept("orm_made.bin"));
        b.run();
        CHECK(contentOf(b.orm()) == bytes);
    }
}

TEST_CASE("the wear layer of an earlier export is the one a full run makes", "[core][native][wear][export][kept]") {
    Built b("kept-wear");
    const std::string first = contentOf(b.run().files.front());
    const fs::path file = b.kept("wear_plain.bin");
    REQUIRE(fs::exists(file));
    const auto written = fs::last_write_time(file);
    CHECK(contentOf(b.run().files.front()) == first);
    CHECK(fs::last_write_time(file) == written);

    // The door is the one mesh placed once, so it is the one that is baked.
    SECTION("a moved mesh is baked again") {
        b.scene.instances[2].transform[12] += 0.25;
        b.write();
        b.run();
        CHECK(fs::last_write_time(file) != written);
    }
    SECTION("another shape is baked again") {
        b.scene.meshes[1] = cubeMesh("SM_Small", 1.5f);
        b.write();
        b.run();
        CHECK(fs::last_write_time(file) != written);
    }
    SECTION("a damaged file is left aside") {
        damage(file);
        CHECK(contentOf(b.run().files.front()) == first);
    }
}

TEST_CASE("the far version of an earlier send is taken again for the same building only", "[core][native][export][far][kept]") {
    Built b("kept-far");
    const auto colour = [&] { return contentOf(b.dir.path() / "link" / "Textures" / "Sample_Far_BaseColor.png"); };
    const ExportReport first = b.run(true);
    REQUIRE(first.budget.farOutput);
    const std::string picked = colour();
    REQUIRE_FALSE(picked.empty());
    const fs::path file = b.kept("far_version.bin");
    REQUIRE(fs::exists(file));
    const auto written = fs::last_write_time(file);

    const ExportReport same = b.run(true);
    REQUIRE(same.budget.farOutput);
    CHECK(fs::last_write_time(file) == written);
    CHECK(colour() == picked);
    CHECK(same.budget.farOutput->triangles == first.budget.farOutput->triangles);
    CHECK(same.budget.farOutput->sourceTriangles == first.budget.farOutput->sourceTriangles);

    SECTION("a moved wall makes it again") {
        b.scene.instances[0].transform[12] += 0.5;
        b.write();
        b.run(true);
        CHECK(fs::last_write_time(file) != written);
    }
    SECTION("another wall colour makes it again") {
        b.scene.materials[1].baseColour = {0.1f, 0.9f, 0.1f, 1.0f};
        b.write();
        b.run(true);
        CHECK(fs::last_write_time(file) != written);
    }
    SECTION("a changed wall picture makes it again") {
        picture(b.dir.path() / "maps" / "colour.png", "base_color", 16, cv::Scalar(200, 10, 10), CV_8UC3);
        b.run(true);
        CHECK(fs::last_write_time(file) != written);
    }
    SECTION("moved furniture does not") {
        NativeInstance chair = b.scene.instances[2];
        chair.object = "f1_chair";
        chair.id = "chair";
        chair.kind = "item";
        chair.group = "props";
        chair.opening.reset();
        b.scene.instances.push_back(chair);
        b.write();
        b.run(true);
        const auto withChair = fs::last_write_time(file);
        b.scene.instances.back().transform[12] += 1.0;
        b.write();
        b.run(true);
        CHECK(fs::last_write_time(file) == withChair);
        CHECK(colour() == picked);
    }
    SECTION("a damaged file is made again") {
        damage(file);
        b.run(true);
        CHECK(colour() == picked);
    }
}

TEST_CASE("the hash of a smaller picture is kept while the picture stays", "[core][native][export][limits][kept]") {
    Built b("kept-limits");
    const fs::path source = b.dir.path() / "maps" / "colour.png";
    b.scene.materials[0].textures[0] = picture(source, "base_color", 256, cv::Scalar(20, 60, 200), CV_8UC3);
    b.write();
    b.project.settings.budget.textureSize = 128;
    const ExportReport first = b.run();
    const fs::path file = b.kept("limit_hashes.bin");
    REQUIRE(fs::exists(file));
    const auto written = fs::last_write_time(file);
    const std::string colour = contentOf(first.texturesFolder / "colour.png");
    b.run();
    CHECK(fs::last_write_time(file) == written);

    SECTION("a changed picture gives another one") {
        picture(source, "base_color", 256, cv::Scalar(200, 10, 10), CV_8UC3);
        const ExportReport report = b.run();
        CHECK(contentOf(report.texturesFolder / "colour.png") != colour);
    }
    SECTION("a damaged record is left aside") {
        damage(file);
        const ExportReport report = b.run();
        CHECK(contentOf(report.texturesFolder / "colour.png") == colour);
    }
}

TEST_CASE("an export asked to reuse nothing forgets the kept work", "[core][native][export][kept]") {
    Built b("kept-forget");
    b.run();
    const auto written = fs::last_write_time(b.orm());
    ExportRequest r;
    r.projectFolder = b.dir.path();
    r.project = b.project;
    r.reuse = false;
    r.settings.force = true;
    r.settings.shaping.packOrm = true;
    requireOk(runExport(r).status);
    CHECK(fs::last_write_time(b.orm()) != written);
}
