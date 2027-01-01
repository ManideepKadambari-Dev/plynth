#include "OwnUvLayout.h"

#include "StepKit.h"

#include "plynth/core/native/NativeMesh.h"

#include <xatlas.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace plynth::nativekit {

namespace {

constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
constexpr double kNoArea = 1e-14;
constexpr double kNoUvArea = 1e-13;
constexpr double kFarApart = 2.0;     // in cells, for a face that is not stretched: further apart is another surface
constexpr double kMostStretch = 8.0;
constexpr double kHalfCell = 0.7072;   // from the middle of a cell to its corner
constexpr double kFlatEnough = 0.5;   // how far a face may turn from the first face of a flat piece, as a cosine
constexpr std::size_t kMostPieces = 200000;
constexpr int kReach = 1 << 19;

std::uint64_t mixed(std::uint64_t v) {
    v ^= v >> 33;
    v *= 0xff51afd7ed558ccdULL;
    v ^= v >> 33;
    v *= 0xc4ceb9fe1a85ec53ULL;
    return v ^ (v >> 33);
}

// Gives equal corners one number: the same place and, when asked, the same UV.
std::vector<std::uint32_t> weld(const NativeMesh& mesh, bool withUv) {
    const std::size_t count = mesh.positions.size();
    std::size_t size = 16;
    while (size < count * 2) size *= 2;
    std::vector<std::uint32_t> table(size, kNone);
    std::vector<std::uint32_t> out(count);
    const auto bits = [](float f) { return std::bit_cast<std::uint32_t>(f + 0.0f); };
    for (std::size_t i = 0; i < count; ++i) {
        const Float3& p = mesh.positions[i];
        const Float2 uv = withUv ? mesh.uvs[0][i] : Float2{};
        std::uint64_t h = mixed((std::uint64_t(bits(p.x)) << 32) | bits(p.y));
        h = mixed(h ^ ((std::uint64_t(bits(p.z)) << 32) | bits(uv.x)));
        h = mixed(h ^ bits(uv.y));
        for (std::size_t at = h & (size - 1);; at = (at + 1) & (size - 1)) {
            if (table[at] == kNone) {
                table[at] = static_cast<std::uint32_t>(i);
                out[i] = static_cast<std::uint32_t>(i);
                break;
            }
            const std::uint32_t other = table[at];
            if (mesh.positions[other] == p && (!withUv || mesh.uvs[0][other] == uv)) {
                out[i] = other;
                break;
            }
        }
    }
    return out;
}

// The faces at every welded corner.
struct FacesAt {
    std::vector<std::uint32_t> start;
    std::vector<std::uint32_t> faces;

    FacesAt(const NativeMesh& mesh, const std::vector<std::uint32_t>& corner) : start(corner.size() + 1, 0), faces(mesh.indices.size()) {
        for (const std::uint32_t i : mesh.indices) ++start[corner[i] + 1];
        for (std::size_t i = 1; i < start.size(); ++i) start[i] += start[i - 1];
        std::vector<std::uint32_t> next(start.begin(), start.end() - 1);
        for (std::size_t k = 0; k < mesh.indices.size(); ++k) faces[next[corner[mesh.indices[k]]]++] = static_cast<std::uint32_t>(k / 3);
    }
};

struct Face {
    std::array<Vec3, 3> p;
    Vec3 normal;
};

// Which surface lies on every cell of every piece, so a piece never takes a face that would lie over another one.
class Taken {
public:
    explicit Taken(std::size_t faces) {
        std::size_t size = 1024;
        while (size < faces * 2) size *= 2;
        spots_.resize(size);
    }

    // Takes the cells a face covers, or leaves everything as it was when another surface has one of them.
    bool take(std::uint32_t piece, const std::array<std::array<double, 2>, 3>& at, const Face& face, double cell) {
        found_.clear();
        double stretch = 1.0;
        for (std::size_t c = 0; c < 3; ++c) {
            const std::size_t d = (c + 1) % 3;
            const double flat = cell * std::hypot(at[d][0] - at[c][0], at[d][1] - at[c][1]);
            stretch = std::max(stretch, length(face.p[d] - face.p[c]) / std::max(flat, 1e-9));
        }
        const double near = kFarApart * cell * std::min(stretch, kMostStretch);
        const auto look = [&](int x, int y, const Vec3& place) {
            if (std::abs(x) >= kReach || std::abs(y) >= kReach) return false;
            const std::uint64_t key = (std::uint64_t(piece + 1) << 40) | (std::uint64_t(x + kReach) << 20) | std::uint64_t(y + kReach);
            std::size_t s = mixed(key) & (spots_.size() - 1);
            while (spots_[s].key != 0 && spots_[s].key != key) s = (s + 1) & (spots_.size() - 1);
            if (spots_[s].key == key) {
                const Spot& spot = spots_[s];
                if (length(toVec(spot.place) - place) > near || dot(toVec(spot.normal), face.normal) < -0.2) return false;
            } else {
                found_.push_back({key, toFloat(place), toFloat(face.normal)});
            }
            return true;
        };
        const Vec3 middle = (face.p[0] + face.p[1] + face.p[2]) * (1.0 / 3.0);
        const double mx = (at[0][0] + at[1][0] + at[2][0]) / 3.0;
        const double my = (at[0][1] + at[1][1] + at[2][1]) / 3.0;
        if (!(std::abs(mx) < kReach) || !(std::abs(my) < kReach)) return false;
        if (!look(static_cast<int>(std::floor(mx)), static_cast<int>(std::floor(my)), middle)) return false;
        // Every cell the face touches counts, not only those whose middle it covers. Neighbours share cells, but there their
        // surfaces are next to each other too.
        const double det = (at[1][1] - at[2][1]) * (at[0][0] - at[2][0]) + (at[2][0] - at[1][0]) * (at[0][1] - at[2][1]);
        const auto [x0, x1] = std::minmax({at[0][0], at[1][0], at[2][0]});
        const auto [y0, y1] = std::minmax({at[0][1], at[1][1], at[2][1]});
        if (std::abs(det) > 1e-9 && (x1 - x0) * (y1 - y0) < 2e7) {
            const double slackA = kHalfCell * std::hypot(at[1][0] - at[2][0], at[1][1] - at[2][1]) / std::abs(det);
            const double slackB = kHalfCell * std::hypot(at[2][0] - at[0][0], at[2][1] - at[0][1]) / std::abs(det);
            const double slackC = kHalfCell * std::hypot(at[0][0] - at[1][0], at[0][1] - at[1][1]) / std::abs(det);
            for (int y = static_cast<int>(std::floor(y0)); y <= y1; ++y) {
                for (int x = static_cast<int>(std::floor(x0)); x <= x1; ++x) {
                    const double px = x + 0.5 - at[2][0];
                    const double py = y + 0.5 - at[2][1];
                    const double a = ((at[1][1] - at[2][1]) * px + (at[2][0] - at[1][0]) * py) / det;
                    const double b = ((at[2][1] - at[0][1]) * px + (at[0][0] - at[2][0]) * py) / det;
                    if (a < -slackA || b < -slackB || 1.0 - a - b < -slackC) continue;
                    const double ka = std::clamp(a, 0.0, 1.0);
                    const double kb = std::clamp(b, 0.0, 1.0 - ka);
                    if (!look(x, y, face.p[0] * ka + face.p[1] * kb + face.p[2] * (1.0 - ka - kb))) return false;
                }
            }
        }
        for (const Spot& spot : found_) put(spot);
        return true;
    }

private:
    struct Spot {
        std::uint64_t key = 0;
        Float3 place;
        Float3 normal;
    };

    void put(const Spot& spot) {
        if ((used_ + 1) * 10 > spots_.size() * 7) {
            std::vector<Spot> old(spots_.size() * 2);
            old.swap(spots_);
            used_ = 0;
            for (const Spot& o : old) {
                if (o.key != 0) insert(o);
            }
        }
        insert(spot);
    }

    void insert(const Spot& spot) {
        std::size_t s = mixed(spot.key) & (spots_.size() - 1);
        while (spots_[s].key != 0 && spots_[s].key != spot.key) s = (s + 1) & (spots_.size() - 1);
        if (spots_[s].key == 0) {
            spots_[s] = spot;
            ++used_;
        }
    }

    std::vector<Spot> spots_;
    std::vector<Spot> found_;
    std::size_t used_ = 0;
};

struct AtlasHolder {
    xatlas::Atlas* atlas = xatlas::Create();
    AtlasHolder() = default;
    AtlasHolder(const AtlasHolder&) = delete;
    AtlasHolder& operator=(const AtlasHolder&) = delete;
    ~AtlasHolder() { xatlas::Destroy(atlas); }
};

}

std::optional<LightmapLayout> makeOwnUvLayout(const NativeMesh& mesh, double texelsPerMetre, int paddingTexels) {
    const std::size_t count = mesh.indices.size() / 3;
    if (count == 0 || mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) return std::nullopt;
    const std::vector<Float2>& uv = mesh.uvs[0];
    const auto faceOf = [&](std::size_t f) {
        Face face;
        for (std::size_t c = 0; c < 3; ++c) face.p[c] = toVec(mesh.positions[mesh.indices[f * 3 + c]]);
        face.normal = triangleNormal(face.p[0], face.p[1], face.p[2]);
        return face;
    };

    // The area of every face on the surface and in the UV map, where a mirrored face has a negative one.
    std::vector<float> area(count);
    std::vector<float> uvArea(count);
    for (std::size_t f = 0; f < count; ++f) {
        const Vec3 a = toVec(mesh.positions[mesh.indices[f * 3]]);
        area[f] = static_cast<float>(0.5 * length(cross(toVec(mesh.positions[mesh.indices[f * 3 + 1]]) - a, toVec(mesh.positions[mesh.indices[f * 3 + 2]]) - a)));
        const Float2& u0 = uv[mesh.indices[f * 3]];
        const Float2& u1 = uv[mesh.indices[f * 3 + 1]];
        const Float2& u2 = uv[mesh.indices[f * 3 + 2]];
        uvArea[f] = static_cast<float>(0.5 * ((double(u1.x) - u0.x) * (double(u2.y) - u0.y) - (double(u2.x) - u0.x) * (double(u1.y) - u0.y)));
    }
    // The check for faces over each other looks as closely as the mesh is made: a cell is about two faces wide.
    double surface = 0.0;
    for (const float a : area) surface += a;
    const double cell = std::clamp(2.0 * std::sqrt(surface / static_cast<double>(count)), 1e-5, 1.0 / texelsPerMetre);
    const auto usable = [&](std::size_t f) { return area[f] > kNoArea && std::isfinite(uvArea[f]) && std::abs(uvArea[f]) > kNoUvArea; };

    // The UV pieces of the mesh, each with the scale that gives it its real size.
    const std::vector<std::uint32_t> corner = weld(mesh, true);
    const FacesAt around(mesh, corner);
    std::vector<std::uint32_t> island(count, kNone);
    std::vector<double> scale;
    std::vector<std::uint32_t> open;
    for (std::size_t seed = 0; seed < count; ++seed) {
        if (island[seed] != kNone || !usable(seed)) continue;
        const auto id = static_cast<std::uint32_t>(scale.size());
        double real = 0.0;
        double flat = 0.0;
        open.assign(1, static_cast<std::uint32_t>(seed));
        island[seed] = id;
        while (!open.empty()) {
            const std::uint32_t f = open.back();
            open.pop_back();
            real += area[f];
            flat += std::abs(uvArea[f]);
            for (std::size_t c = 0; c < 3; ++c) {
                const std::uint32_t at = corner[mesh.indices[std::size_t(f) * 3 + c]];
                for (std::uint32_t k = around.start[at]; k < around.start[at + 1]; ++k) {
                    const std::uint32_t g = around.faces[k];
                    if (island[g] != kNone || !usable(g) || (uvArea[g] > 0) != (uvArea[f] > 0)) continue;
                    island[g] = id;
                    open.push_back(g);
                }
            }
        }
        scale.push_back(std::sqrt(real / flat));
    }

    // Grows every piece from face to face, breadth first, and starts a new one where the surface would lie over itself.
    std::vector<std::uint32_t> piece(count, kNone);
    std::vector<Float2> flat(mesh.indices.size());
    Taken taken(count);
    std::uint32_t pieces = 0;
    const auto grow = [&](std::size_t seed, const FacesAt& next, const std::vector<std::uint32_t>& corners, const auto& allowed, const auto& placeOf) {
        const std::uint32_t id = pieces++;
        const auto add = [&](std::uint32_t f) {
            const Face face = faceOf(f);
            std::array<std::array<double, 2>, 3> at{};
            for (std::size_t c = 0; c < 3; ++c) at[c] = placeOf(f, c);
            std::array<std::array<double, 2>, 3> cells = at;
            for (auto& t : cells) t = {t[0] / cell, t[1] / cell};
            if (!taken.take(id, cells, face, cell) && f != seed) return;
            piece[f] = id;
            for (std::size_t c = 0; c < 3; ++c) flat[std::size_t(f) * 3 + c] = {static_cast<float>(at[c][0]), static_cast<float>(at[c][1])};
            open.push_back(f);
        };
        open.clear();
        add(static_cast<std::uint32_t>(seed));
        for (std::size_t head = 0; head < open.size(); ++head) {
            for (std::size_t c = 0; c < 3; ++c) {
                const std::uint32_t at = corners[mesh.indices[std::size_t(open[head]) * 3 + c]];
                for (std::uint32_t k = next.start[at]; k < next.start[at + 1]; ++k) {
                    const std::uint32_t g = next.faces[k];
                    if (piece[g] == kNone && allowed(g)) add(g);
                }
            }
        }
    };
    for (std::size_t seed = 0; seed < count; ++seed) {
        if (piece[seed] != kNone || island[seed] == kNone) continue;
        if (pieces >= kMostPieces) return std::nullopt;
        const std::uint32_t home = island[seed];
        const Float2 from = uv[mesh.indices[seed * 3]];
        const double side = uvArea[seed] > 0 ? scale[home] : -scale[home];
        grow(seed, around, corner, [&](std::uint32_t g) { return island[g] == home; },
             [&](std::uint32_t f, std::size_t c) {
                 const Float2& at = uv[mesh.indices[std::size_t(f) * 3 + c]];
                 return std::array<double, 2>{(double(at.x) - from.x) * side, (double(at.y) - from.y) * scale[home]};
             });
    }
    bool bare = false;
    for (std::size_t f = 0; f < count && !bare; ++f) bare = piece[f] == kNone && area[f] > kNoArea;
    if (bare) {
        const std::vector<std::uint32_t> places = weld(mesh, false);
        const FacesAt touching(mesh, places);
        for (std::size_t seed = 0; seed < count; ++seed) {
            if (piece[seed] != kNone || !(area[seed] > kNoArea)) continue;
            if (pieces >= kMostPieces) return std::nullopt;
            const Face first = faceOf(seed);
            const Vec3 n = first.normal;
            const Vec3 right = normalized(cross(std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, n));
            const Vec3 up = cross(n, right);
            grow(seed, touching, places, [&](std::uint32_t g) { return area[g] > kNoArea && dot(faceOf(g).normal, n) > kFlatEnough; },
                 [&](std::uint32_t f, std::size_t c) {
                     const Vec3 d = toVec(mesh.positions[mesh.indices[std::size_t(f) * 3 + c]]) - first.p[0];
                     return std::array<double, 2>{dot(d, right), dot(d, up)};
                 });
        }
    }
    if (pieces == 0) return std::nullopt;

    // A corner used by two pieces becomes two corners.
    LightmapLayout layout;
    const std::size_t own = mesh.positions.size();
    std::vector<std::uint32_t> home(own, kNone);
    std::vector<std::uint32_t> nextCopy(own, kNone);
    std::vector<Float2> places(own);
    layout.indices.resize(mesh.indices.size());
    for (std::size_t k = 0; k < mesh.indices.size(); ++k) {
        const std::uint32_t id = piece[k / 3];
        const std::uint32_t source = mesh.indices[k];
        layout.indices[k] = source;
        if (id == kNone) continue;
        std::uint32_t at = source;
        while (home[at] != id && home[at] != kNone && nextCopy[at] != kNone) at = nextCopy[at];
        if (home[at] == kNone) {
            home[at] = id;
            places[at] = flat[k];
        } else if (home[at] != id) {
            const auto made = static_cast<std::uint32_t>(places.size());
            nextCopy[at] = made;
            home.push_back(id);
            nextCopy.push_back(kNone);
            places.push_back(flat[k]);
            layout.extra.push_back(source);
            at = made;
        }
        layout.indices[k] = at;
    }

    // xatlas leaves out faces smaller than a fixed number, so it gets the pieces in cells instead of metres.
    for (Float2& at : places) at = {static_cast<float>(at.x / cell), static_cast<float>(at.y / cell)};
    AtlasHolder holder;
    std::vector<std::uint32_t> known;
    std::vector<std::uint32_t> pieceOf;
    known.reserve(mesh.indices.size());
    pieceOf.reserve(count);
    for (std::size_t f = 0; f < count; ++f) {
        if (piece[f] == kNone) continue;
        for (std::size_t c = 0; c < 3; ++c) known.push_back(layout.indices[f * 3 + c]);
        pieceOf.push_back(piece[f]);
    }
    xatlas::UvMeshDecl decl;
    decl.vertexUvData = places.data();
    decl.vertexStride = sizeof(Float2);
    decl.vertexCount = static_cast<std::uint32_t>(places.size());
    decl.indexData = known.data();
    decl.indexCount = static_cast<std::uint32_t>(known.size());
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    decl.faceMaterialData = pieceOf.data();
    if (xatlas::AddUvMesh(holder.atlas, decl) != xatlas::AddMeshError::Success) return std::nullopt;
    xatlas::PackOptions pack;
    pack.padding = static_cast<std::uint32_t>(paddingTexels);
    pack.texelsPerUnit = static_cast<float>(texelsPerMetre * cell);
    xatlas::ComputeCharts(holder.atlas);
    xatlas::PackCharts(holder.atlas, pack);
    const xatlas::Atlas& atlas = *holder.atlas;
    if (atlas.meshCount != 1 || atlas.atlasCount != 1 || atlas.width == 0 || atlas.height == 0) return std::nullopt;
    const xatlas::Mesh& out = atlas.meshes[0];
    if (out.vertexCount != places.size()) return std::nullopt;
    layout.uv.assign(places.size(), Float2{});
    for (std::size_t v = 0; v < places.size(); ++v) {
        if (home[v] == kNone) continue;
        const xatlas::Vertex& made = out.vertexArray[v];
        if (made.atlasIndex < 0) continue;
        layout.uv[v] = {std::clamp(made.uv[0] / static_cast<float>(atlas.width), 0.0f, 1.0f), std::clamp(made.uv[1] / static_cast<float>(atlas.height), 0.0f, 1.0f)};
    }
    // A face without a place in the picture goes to one point, where it covers nothing.
    std::vector<std::uint32_t> parked(own, kNone);
    for (std::size_t f = 0; f < count; ++f) {
        bool placed = piece[f] != kNone;
        for (std::size_t c = 0; c < 3 && placed; ++c) placed = out.vertexArray[layout.indices[f * 3 + c]].atlasIndex >= 0;
        if (placed) continue;
        for (std::size_t c = 0; c < 3; ++c) {
            const std::uint32_t source = mesh.indices[f * 3 + c];
            if (parked[source] == kNone) {
                parked[source] = static_cast<std::uint32_t>(layout.uv.size());
                layout.uv.push_back({0.0f, 0.0f});
                layout.extra.push_back(source);
            }
            layout.indices[f * 3 + c] = parked[source];
        }
    }
    return layout;
}

}
