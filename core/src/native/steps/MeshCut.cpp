#include "MeshCut.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace plynth::nativecut {

namespace {

// The weathering of a point nothing is painted on.
constexpr Float4 kClean{0.0f, 0.0f, 0.0f, 1.0f};
// The baked wear of an open flat face.
constexpr Float4 kNoWear{1.0f, 0.5f, 1.0f, 1.0f};

Float3 turned(const NativeMatrix& m, Float3 v)
{
    return Float3{static_cast<float>(m[0] * v.x + m[4] * v.y + m[8] * v.z), static_cast<float>(m[1] * v.x + m[5] * v.y + m[9] * v.z),
                  static_cast<float>(m[2] * v.x + m[6] * v.y + m[10] * v.z)};
}

double determinantOf(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

}

// A point moved by a placement.
Float3 moved(const NativeMatrix& m, Float3 p)
{
    Float3 out = turned(m, p);
    out.x += static_cast<float>(m[12]);
    out.y += static_cast<float>(m[13]);
    out.z += static_cast<float>(m[14]);
    return out;
}

// The triangles of level 0 that are chosen, on their own.
NativeMesh pickTriangles(const NativeMesh& mesh, const std::vector<char>& chosen, bool hashed)
{
    NativeMesh out;
    out.name = mesh.name;
    out.collision = mesh.collision;
    out.hulls = mesh.hulls;
    out.translucent = mesh.translucent;
    out.uvs.resize(mesh.uvs.size());
    constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> remap(mesh.positions.size(), none);
    std::vector<std::uint32_t> order;
    for (const NativeSubmesh& sub : mesh.submeshes) {
        NativeSubmesh next;
        next.slot = sub.slot;
        next.firstIndex = static_cast<std::uint32_t>(out.indices.size());
        for (std::uint32_t i = sub.firstIndex; i + 2 < sub.firstIndex + sub.indexCount; i += 3) {
            const std::size_t triangle = i / 3;
            if (triangle >= chosen.size() || !chosen[triangle]) continue;
            for (std::uint32_t c = 0; c < 3; ++c) {
                const std::uint32_t old = mesh.indices[i + c];
                if (remap[old] == none) {
                    remap[old] = static_cast<std::uint32_t>(order.size());
                    order.push_back(old);
                }
                out.indices.push_back(remap[old]);
            }
        }
        next.indexCount = static_cast<std::uint32_t>(out.indices.size()) - next.firstIndex;
        if (next.indexCount > 0) out.submeshes.push_back(std::move(next));
    }
    for (const std::uint32_t old : order) {
        out.positions.push_back(mesh.positions[old]);
        if (!mesh.normals.empty()) out.normals.push_back(mesh.normals[old]);
        if (!mesh.tangents.empty()) out.tangents.push_back(mesh.tangents[old]);
        if (!mesh.colours.empty()) out.colours.push_back(mesh.colours[old]);
        if (!mesh.weathering.empty()) out.weathering.push_back(mesh.weathering[old]);
    }
    for (std::size_t set = 0; set < mesh.uvs.size(); ++set) {
        for (const std::uint32_t old : order) out.uvs[set].push_back(old < mesh.uvs[set].size() ? mesh.uvs[set][old] : Float2{});
    }
    if (hashed) setMeshHash(out);
    return out;
}

MeshJoin::Run& MeshJoin::run(const std::string& slot)
{
    for (Run& r : slots_) {
        if (r.slot == slot) return r;
    }
    slots_.push_back(Run{slot, {}});
    return slots_.back();
}

// Adds the chosen triangles of a mesh, moved by its placement.
void MeshJoin::add(const NativeMesh& mesh, const NativeMatrix& placement, const std::vector<char>& chosen)
{
    const bool worn = !mesh.colours.empty() && mesh.colours.size() == mesh.positions.size();
    worn_ = worn_ || worn;
    const bool flip = determinantOf(placement) < 0.0;
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    const bool hasNormal = mesh.normals.size() == mesh.positions.size();
    const bool painted = mesh.weathering.size() == mesh.positions.size() && !mesh.weathering.empty();
    painted_ = painted_ || painted;
    for (const NativeSubmesh& sub : mesh.submeshes) {
        Run& target = run(sub.slot);
        std::map<std::uint32_t, std::uint32_t> remap;
        for (std::uint32_t i = sub.firstIndex; i + 2 < sub.firstIndex + sub.indexCount; i += 3) {
            const std::size_t triangle = i / 3;
            if (!chosen.empty() && (triangle >= chosen.size() || !chosen[triangle])) continue;
            std::uint32_t corner[3];
            for (std::uint32_t c = 0; c < 3; ++c) {
                const std::uint32_t old = mesh.indices[i + c];
                const auto found = remap.find(old);
                if (found != remap.end()) {
                    corner[c] = found->second;
                    continue;
                }
                const auto fresh = static_cast<std::uint32_t>(positions_.size());
                wear_.push_back(worn ? mesh.colours[old] : kNoWear);
                positions_.push_back(moved(placement, mesh.positions[old]));
                Float3 n = hasNormal ? turned(placement, mesh.normals[old]) : Float3{0, 0, 1};
                const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (length > 1e-9f) n = Float3{n.x / length, n.y / length, n.z / length};
                normals_.push_back(n);
                uvs_.push_back(hasUv ? mesh.uvs[0][old] : Float2{});
                weathering_.push_back(painted ? mesh.weathering[old] : kClean);
                remap[old] = fresh;
                corner[c] = fresh;
            }
            if (flip) std::swap(corner[1], corner[2]);
            target.indices.insert(target.indices.end(), corner, corner + 3);
        }
    }
}

// Adds one triangle.
void MeshJoin::addTriangle(const std::string& slot, const Float3 (&points)[3], Float3 normal, const Float2 (&uv)[3])
{
    Run& target = run(slot);
    for (int c = 0; c < 3; ++c) {
        target.indices.push_back(static_cast<std::uint32_t>(positions_.size()));
        wear_.push_back(kNoWear);
        positions_.push_back(points[c]);
        normals_.push_back(normal);
        uvs_.push_back(uv[c]);
        weathering_.push_back(kClean);
    }
}

// The joined mesh.
NativeMesh MeshJoin::finish(const std::string& name) const
{
    NativeMesh out;
    out.name = name;
    if (worn_) out.colours = wear_;
    out.positions = positions_;
    out.normals = normals_;
    out.uvs.push_back(uvs_);
    if (painted_) out.weathering = weathering_;
    for (const Run& r : slots_) {
        if (r.indices.empty()) continue;
        NativeSubmesh sub;
        sub.slot = r.slot;
        sub.firstIndex = static_cast<std::uint32_t>(out.indices.size());
        sub.indexCount = static_cast<std::uint32_t>(r.indices.size());
        out.indices.insert(out.indices.end(), r.indices.begin(), r.indices.end());
        out.submeshes.push_back(std::move(sub));
    }
    out.collision = AssemblyCollision::None;
    setMeshHash(out);
    return out;
}

// The materials of an instance for a piece cut from its mesh: each slot of the piece keeps the material the whole mesh had
// for it.
std::vector<std::string> materialsFor(const NativeMesh& whole, const std::vector<std::string>& materials, const NativeMesh& piece)
{
    if (materials.empty()) return {};
    std::vector<std::string> out;
    for (const NativeSubmesh& sub : piece.submeshes) {
        std::string chosen;
        for (std::size_t s = 0; s < whole.submeshes.size() && s < materials.size(); ++s) {
            if (whole.submeshes[s].slot == sub.slot) chosen = materials[s];
        }
        out.push_back(chosen);
    }
    return out;
}

}
