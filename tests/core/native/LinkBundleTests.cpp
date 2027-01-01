#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include <plynth/core/native/LinkBundle.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Ordered JSON as the plain JSON the schema checker takes.
nlohmann::json plain(const Json& json)
{
    return nlohmann::json::parse(json.dump());
}

}

TEST_CASE("a link bundle lists each mesh once with streams that lie in its file", "[core][native][link]") {
    TempDir dir("link-bundle");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    const fs::path folder = dir.path() / "out";
    const LinkBundleMade made = makeLinkBundle(scene, folder, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    CHECK(made.written == 2);
    CHECK(made.kept == 0);
    REQUIRE(made.bundle.meshes.size() == 2);
    for (const LinkBundleMesh& mesh : made.bundle.meshes) {
        CHECK(mesh.changed);
        CHECK(mesh.file == fs::path("Meshes") / (mesh.hash + ".glb"));
        const fs::path file = folder / mesh.file;
        REQUIRE(fs::is_regular_file(file));
        REQUIRE_FALSE(mesh.streams.empty());
        for (const GlbStream& s : mesh.streams) CHECK(s.offset + s.length <= fs::file_size(file));
        CHECK(mesh.slots == std::vector<std::string>{"wall", "trim"});
        CHECK(mesh.submeshes.size() == 2);
    }
    CHECK(made.bundle.textures.size() == 1);
    CHECK(made.bundle.materials.size() == 2);
}

TEST_CASE("a second bundle of the same scene writes no mesh file again", "[core][native][link]") {
    TempDir dir("link-again");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    const fs::path folder = dir.path() / "out";
    const LinkBundleMade first = makeLinkBundle(scene, folder, nullptr, {}, LinkBundleSettings{});
    requireOk(first.status);
    std::vector<std::string> sent;
    for (const LinkBundleMesh& m : first.bundle.meshes) sent.push_back(m.hash);
    const LinkBundleMade second = makeLinkBundle(scene, folder, nullptr, sent, LinkBundleSettings{});
    requireOk(second.status);
    CHECK(second.written == 0);
    CHECK(second.kept == 2);
    for (const LinkBundleMesh& m : second.bundle.meshes) CHECK_FALSE(m.changed);
    CHECK(second.bundle.meshes[0].streams == first.bundle.meshes[0].streams);
}

TEST_CASE("meshes with the same content share one file and its streams but not an id", "[core][native][link]") {
    TempDir dir("link-shared");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    NativeMesh twin = scene.meshes[0];
    twin.name = scene.meshes[0].name + "_with_a_longer_name";
    scene.meshes.push_back(twin);
    const fs::path folder = dir.path() / "out";
    const LinkBundleMade made = makeLinkBundle(scene, folder, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    CHECK(made.written == 2);
    REQUIRE(made.bundle.meshes.size() == 3);
    const LinkBundleMesh& first = made.bundle.meshes[0];
    const LinkBundleMesh& second = made.bundle.meshes[2];
    CHECK(second.file == first.file);
    CHECK(second.streams == first.streams);
    CHECK(second.id != first.id);
    // The index stream the entries name holds the mesh's own indices.
    const auto index = std::find_if(second.streams.begin(), second.streams.end(), [](const GlbStream& s) { return s.name == "index"; });
    REQUIRE(index != second.streams.end());
    std::ifstream in(folder / second.file, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(index->offset));
    std::vector<std::uint32_t> read(static_cast<std::size_t>(index->count));
    in.read(reinterpret_cast<char*>(read.data()), static_cast<std::streamsize>(read.size() * sizeof(std::uint32_t)));
    REQUIRE(in.good());
    CHECK(read == twin.indices);
}

TEST_CASE("the bundle file follows its schema", "[core][native][link]") {
    TempDir dir("link-schema");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    scene.meshes[0].colours.assign(scene.meshes[0].positions.size(), Float4{1.0f, 0.5f, 1.0f, 1.0f});
    setMeshHash(scene.meshes[0]);
    LinkBundleMade made = makeLinkBundle(scene, dir.path() / "out", nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    const std::vector<GlbStream>& streams = made.bundle.meshes[0].streams;
    CHECK(std::any_of(streams.begin(), streams.end(), [](const GlbStream& s) { return s.name == "colour" && s.type == "f32x4"; }));
    made.bundle.steps = {BuildStepTime{"link_bundle", 12}};
    const Json json = linkBundleToJson(made.bundle);
    INFO(schemaProblem("link-bundle.schema.json", plain(json)));
    CHECK(schemaProblem("link-bundle.schema.json", plain(json)).empty());
    CHECK(json["to_unreal"]["scale"] == 100);
    CHECK(json["settings"]["keep_triangle_percent"] == 1);
    const fs::path file = dir.path() / "out" / "Sample_link.json";
    requireOk(writeLinkBundle(file, made.bundle));
    CHECK(fs::is_regular_file(file));
}

TEST_CASE("the plugin's result file is read back", "[core][native][link]") {
    TempDir dir("link-result");
    const fs::path file = dir.path() / "Sample_link_result.json";
    {
        std::ofstream out(file);
        out << R"({"format": "plynth-link-result", "version": 1, "ok": true, "engine_version": "5.9.0",
                   "steps": [{"step": "meshes", "ms": 40}],
                   "meshes": [{"id": "shell_f1", "state": "built", "ms": 30}, {"id": "bad", "state": "failed", "message": "no", "ms": 1}],
                   "peak_bytes": 1048576})";
    }
    const LinkResult result = readLinkResult(file);
    requireOk(result.status);
    CHECK(result.ok);
    CHECK(result.engineVersion == "5.9.0");
    REQUIRE(result.meshes.size() == 2);
    CHECK(result.meshes[1].state == "failed");
    CHECK(result.meshes[1].message == "no");
    CHECK(result.steps[0].ms == 40);
    CHECK(result.peakBytes == 1048576);

    {
        std::ofstream out(file);
        out << R"({"format": "plynth-link-result", "version": 1, "ok": true})";
    }
    CHECK(readLinkResult(file).status.code == ErrorCode::BadFile);
    CHECK(readLinkResult(dir.path() / "none.json").status.code == ErrorCode::NotFound);
}
