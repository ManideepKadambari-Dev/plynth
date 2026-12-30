#include "plynth/core/native/NativeMesh.h"

#include "Sha1.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace plynth {

namespace {

// Adds a count as four little endian bytes.
void addCount(Sha1& sha, std::size_t value)
{
    const std::uint32_t v = static_cast<std::uint32_t>(value);
    const unsigned char bytes[4] = {static_cast<unsigned char>(v & 0xff), static_cast<unsigned char>((v >> 8) & 0xff),
                                    static_cast<unsigned char>((v >> 16) & 0xff), static_cast<unsigned char>((v >> 24) & 0xff)};
    sha.add(bytes, 4);
}

// Adds the floats of a list in memory order, which is little endian on every machine Plynth runs on.
template <typename T>
void addFloats(Sha1& sha, const std::vector<T>& list)
{
    if (!list.empty()) sha.add(list.data(), list.size() * sizeof(T));
}

void addIndices(Sha1& sha, const std::vector<std::uint32_t>& list)
{
    if (!list.empty()) sha.add(list.data(), list.size() * sizeof(std::uint32_t));
}

void addSubmeshes(Sha1& sha, const std::vector<NativeSubmesh>& list)
{
    addCount(sha, list.size());
    for (const NativeSubmesh& s : list) {
        addCount(sha, s.firstIndex);
        addCount(sha, s.indexCount);
        addCount(sha, s.slot.size());
        sha.add(s.slot);
    }
}

}

// The SHA-1 of the data of a mesh.
std::string meshContentHash(const NativeMesh& mesh)
{
    Sha1 sha;
    addCount(sha, mesh.positions.size());
    addCount(sha, mesh.normals.size());
    addCount(sha, mesh.tangents.size());
    addCount(sha, mesh.uvs.size());
    for (const auto& set : mesh.uvs) addCount(sha, set.size());
    addCount(sha, mesh.indices.size());
    addFloats(sha, mesh.positions);
    addFloats(sha, mesh.normals);
    addFloats(sha, mesh.tangents);
    for (const auto& set : mesh.uvs) addFloats(sha, set);
    addIndices(sha, mesh.indices);
    addSubmeshes(sha, mesh.submeshes);
    addCount(sha, mesh.lods.size());
    for (const NativeLod& lod : mesh.lods) {
        addCount(sha, lod.indices.size());
        addIndices(sha, lod.indices);
        addSubmeshes(sha, lod.submeshes);
        sha.add(&lod.error, sizeof(float));
    }
    addCount(sha, static_cast<std::size_t>(mesh.collision));
    addCount(sha, mesh.hulls.size());
    for (const auto& hull : mesh.hulls) {
        addCount(sha, hull.size());
        addFloats(sha, hull);
    }
    const unsigned char translucent = mesh.translucent ? 1 : 0;
    sha.add(&translucent, 1);
    // Only a mesh with a colour layer adds it, so every other mesh keeps the hash it always had.
    if (!mesh.colours.empty()) {
        addCount(sha, mesh.colours.size());
        addFloats(sha, mesh.colours);
    }
    if (!mesh.weathering.empty()) {
        sha.add(std::string("weathering"));
        addCount(sha, mesh.weathering.size());
        addFloats(sha, mesh.weathering);
    }
    return sha.finish();
}

// Works out the bounds and the hash.
void setMeshHash(NativeMesh& mesh)
{
    constexpr float big = std::numeric_limits<float>::max();
    Float3 low{big, big, big};
    Float3 high{-big, -big, -big};
    for (const Float3& p : mesh.positions) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    if (mesh.positions.empty()) {
        low = {};
        high = {};
    }
    mesh.boundsMin = low;
    mesh.boundsMax = high;
    mesh.hash = meshContentHash(mesh);
}

// The triangles of level 0.
long long meshTriangles(const NativeMesh& mesh)
{
    return static_cast<long long>(mesh.indices.size() / 3);
}

// The slot names in submesh order, one each.
std::vector<std::string> meshSlotNames(const NativeMesh& mesh)
{
    std::vector<std::string> names;
    for (const NativeSubmesh& s : mesh.submeshes) {
        if (std::find(names.begin(), names.end(), s.slot) == names.end()) names.push_back(s.slot);
    }
    return names;
}

}
