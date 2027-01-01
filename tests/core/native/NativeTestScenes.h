#pragma once

#include <plynth/core/native/NativeScene.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace plynth::testscenes {

inline void finishMesh(NativeMesh& mesh, const std::string& hash) {
    mesh.boundsMin = {1e30f, 1e30f, 1e30f};
    mesh.boundsMax = {-1e30f, -1e30f, -1e30f};
    for (const auto& p : mesh.positions) {
        mesh.boundsMin = {std::min(mesh.boundsMin.x, p.x), std::min(mesh.boundsMin.y, p.y), std::min(mesh.boundsMin.z, p.z)};
        mesh.boundsMax = {std::max(mesh.boundsMax.x, p.x), std::max(mesh.boundsMax.y, p.y), std::max(mesh.boundsMax.z, p.z)};
    }
    mesh.hash = hash;
    mesh.submeshes = {{0, static_cast<std::uint32_t>(mesh.indices.size()), "wall"}};
}

// A box from the origin to (w, d, h), 12 triangles, one slot, UVs in metres.
inline NativeMesh boxMesh(const std::string& name, float w, float d, float h, const std::string& hash) {
    NativeMesh mesh;
    mesh.name = name;
    const Float3 corners[8] = {{0, 0, 0}, {w, 0, 0}, {w, d, 0}, {0, d, 0}, {0, 0, h}, {w, 0, h}, {w, d, h}, {0, d, h}};
    const int faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    mesh.uvs.resize(1);
    for (const auto& face : faces) {
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        const Float2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int i = 0; i < 4; ++i) {
            mesh.positions.push_back(corners[face[i]]);
            mesh.normals.push_back({0, 0, 1});
            mesh.uvs[0].push_back(uv[i]);
        }
        for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u})
            mesh.indices.push_back(base + i);
    }
    finishMesh(mesh, hash);
    return mesh;
}

// A flat n by n grid of quads over size metres: n * n * 2 triangles.
inline NativeMesh gridMesh(const std::string& name, int n, float size, const std::string& hash) {
    NativeMesh mesh;
    mesh.name = name;
    mesh.uvs.resize(1);
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x) {
            mesh.positions.push_back({size * x / n, size * y / n, 0});
            mesh.normals.push_back({0, 0, 1});
            mesh.uvs[0].push_back({size * x / n, size * y / n});
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const auto a = static_cast<std::uint32_t>(y * (n + 1) + x), b = a + 1, c = a + n + 1, d = c + 1;
            for (std::uint32_t i : {a, b, d, a, d, c})
                mesh.indices.push_back(i);
        }
    finishMesh(mesh, hash);
    return mesh;
}

inline NativeInstance placed(std::size_t mesh, const std::string& kind, const std::string& floor, double x, double y, double z) {
    NativeInstance instance;
    instance.mesh = mesh;
    instance.kind = kind;
    instance.floor = floor;
    instance.group = "shell";
    instance.object = kind + "_" + std::to_string(mesh) + "_" + std::to_string(static_cast<int>(x));
    instance.transform = kNativeIdentity;
    instance.transform[12] = x;
    instance.transform[13] = y;
    instance.transform[14] = z;
    return instance;
}

// Two floors: three wall boxes, a floor slab, one interior prop on each floor from one shared mesh, a ground
// plate for the site and a simpler far box.
inline NativeScene twoFloorScene() {
    NativeScene scene;
    scene.building = "House";
    scene.meshes.push_back(boxMesh("SM_Wall", 4, 0.3f, 3, "wall"));
    scene.meshes.push_back(boxMesh("SM_Prop", 1, 1, 1, "prop"));
    scene.meshes.push_back(gridMesh("SM_Ground", 4, 40, "ground"));
    scene.meshes.push_back(boxMesh("SM_Far", 10, 10, 6, "far"));
    scene.meshes.push_back(boxMesh("SM_Slab", 10, 10, 0.2f, "slab"));
    NativeMaterial brick;
    brick.key = "brick";
    brick.slot = "wall";
    scene.materials.push_back(brick);
    scene.floors = {{"f1", "Ground", 0.0, 3.0}, {"f2", "First", 3.0, 6.0}};
    for (int i = 0; i < 3; ++i) {
        auto wall = placed(0, "walls", "f1", i * 4.0, 0, 0);
        wall.id = "w" + std::to_string(i);
        scene.instances.push_back(wall);
    }
    scene.instances.push_back(placed(4, "slab", "f1", 0, 0, 0));
    auto prop1 = placed(1, "item", "f1", 2, 2, 0);
    prop1.interior = true;
    prop1.group = "props";
    auto prop2 = placed(1, "item", "f2", 2, 2, 3);
    prop2.interior = true;
    prop2.group = "props";
    scene.instances.push_back(prop1);
    scene.instances.push_back(prop2);
    auto ground = placed(2, "ground", "", -15, -15, -0.1);
    ground.group = "exterior";
    ground.group = "props";
    scene.instances.push_back(ground);
    auto far = placed(3, "far", "", 0, 0, 0);
    far.group = "far";
    scene.instances.push_back(far);
    return scene;
}

// A 24 bit BMP with a coloured block on a grey background, for the picture checks.
inline void writeBlockBmp(const std::string& file, int size, int blockX, int blockY, int blockSize) {
    const int rowBytes = (size * 3 + 3) / 4 * 4;
    const std::uint32_t dataSize = static_cast<std::uint32_t>(rowBytes) * size;
    std::vector<unsigned char> bytes(54 + dataSize, 0);
    auto put32 = [&](std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i)
            bytes[at + i] = static_cast<unsigned char>((v >> (8 * i)) & 0xff);
    };
    bytes[0] = 'B';
    bytes[1] = 'M';
    put32(2, 54 + dataSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<std::uint32_t>(size));
    put32(22, static_cast<std::uint32_t>(size));
    bytes[26] = 1;
    bytes[28] = 24;
    put32(34, dataSize);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const bool inBlock = x >= blockX && x < blockX + blockSize && y >= blockY && y < blockY + blockSize;
            unsigned char* px = &bytes[54 + static_cast<std::size_t>(size - 1 - y) * rowBytes + static_cast<std::size_t>(x) * 3];
            px[0] = inBlock ? 40 : 200;
            px[1] = inBlock ? 90 : 200;
            px[2] = inBlock ? 220 : 200;
        }
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

}
