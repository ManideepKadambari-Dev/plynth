#pragma once

#include "../TestSupport.h"

#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/native/NativeScene.h>

#include <cstring>
#include <iterator>
#include <vector>
#include <filesystem>
#include <fstream>
#include <string>

namespace plynth::test {

// A unit cube of two material slots with normals, one UV set and a hash.
inline NativeMesh cubeMesh(const std::string& name, float size = 1.0f)
{
    NativeMesh mesh;
    mesh.name = name;
    const float s = size / 2.0f;
    const float corners[8][3] = {{-s, -s, 0}, {s, -s, 0}, {s, s, 0}, {-s, s, 0}, {-s, -s, size}, {s, -s, size}, {s, s, size}, {-s, s, size}};
    for (const auto& c : corners) {
        mesh.positions.push_back(Float3{c[0], c[1], c[2]});
        mesh.normals.push_back(Float3{c[0] / s, c[1] / s, 0.5f});
    }
    mesh.uvs.push_back({});
    for (const Float3& p : mesh.positions) mesh.uvs[0].push_back(Float2{p.x, p.y});
    const std::uint32_t walls[] = {0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    const std::uint32_t caps[] = {0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7};
    mesh.indices.assign(std::begin(walls), std::end(walls));
    mesh.indices.insert(mesh.indices.end(), std::begin(caps), std::end(caps));
    mesh.submeshes.push_back(NativeSubmesh{0, 24, "wall"});
    mesh.submeshes.push_back(NativeSubmesh{24, 12, "trim"});
    mesh.collision = AssemblyCollision::Convex;
    mesh.hulls.push_back({Float3{-s, -s, 0}, Float3{s, -s, 0}, Float3{s, s, size}, Float3{-s, s, size}});
    setMeshHash(mesh);
    return mesh;
}

inline NativeMaterial plainMaterial(const std::string& key, const std::string& slot)
{
    NativeMaterial m;
    m.key = key;
    m.slot = slot;
    m.baseColour = {0.5f, 0.25f, 0.125f, 1.0f};
    m.metallic = 0.25f;
    m.roughness = 0.75f;
    m.tileSize = 2.0;
    m.hash = std::string(40, 'a');
    return m;
}

// A scene of two cubes placed three times with two materials, one with a texture file.
inline NativeScene sampleScene(const std::filesystem::path& folder)
{
    NativeScene scene;
    scene.building = "Sample";
    NativeMaterial wall = plainMaterial("brick_red", "wall");
    const std::filesystem::path png = (folder / "tex" / "wall.png").lexically_normal();
    std::filesystem::create_directories(png.parent_path());
    std::ofstream(png, std::ios::binary) << "not really a picture";
    LibraryTexture texture;
    texture.hash = "0123456789abcdef";
    texture.file = png;
    texture.role = "base_color";
    texture.colourSpace = "srgb";
    texture.bits = 8;
    texture.width = 4;
    texture.height = 4;
    wall.textures.push_back(texture);
    wall.hash = std::string(40, 'b');
    NativeMaterial trim = plainMaterial("white_trim", "trim");
    trim.hash = std::string(40, 'c');
    scene.materials = {wall, trim};

    const std::size_t big = addSceneMesh(scene, cubeMesh("SM_Big", 2.0f));
    const std::size_t small = addSceneMesh(scene, cubeMesh("SM_Small", 1.0f));
    NativeInstance a;
    a.mesh = big;
    a.object = "f1_w1_Wall";
    a.kind = "wall";
    a.id = "w1";
    a.floor = "f1";
    a.group = "shell";
    a.transform[12] = 3.5;
    a.transform[13] = -1.25;
    a.transform[14] = 0.5;
    NativeInstance b = a;
    b.object = "f1_w2_Wall";
    b.id = "w2";
    b.transform = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 7.125, 0.0625, 0, 1};
    b.interior = true;
    b.materials = {"white_trim", ""};
    b.tags = {"Plynth.Wall"};
    b.customData = {1, 1, 1, 0.25, 0};
    b.minDistance = 1.5;
    b.maxDistance = 90.0;
    NativeInstance c;
    c.mesh = small;
    c.object = "f1_o1_Door";
    c.kind = "door";
    c.id = "o1";
    c.floor = "f1";
    c.group = "openings";
    c.opening = NativeOpening{"o1", Vec3{1.0, 2.0, 0.0}, 80.0, true};
    c.library = NativeLibrarySource{"chair_oak", "ab12cd", "0123456789abcdef"};
    scene.instances = {a, b, c};
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
    scene.tags = {"Plynth.Building"};
    return scene;
}

// The JSON chunk of a GLB held in memory.
inline nlohmann::json glbJson(const std::vector<std::byte>& bytes)
{
    std::uint32_t size = 0;
    std::memcpy(&size, bytes.data() + 12, 4);
    const char* begin = reinterpret_cast<const char*>(bytes.data() + 20);
    return nlohmann::json::parse(begin, begin + size);
}

}
