#include "StepKit.h"
#include "SurfacePlacement.h"
#include "Topology.h"
#include "UvProject.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <unordered_map>

namespace plynth {

namespace {

constexpr int kUvsOrder = 400;
constexpr double kMinLength = 1e-6;
constexpr double kFlatLimit = std::numbers::sqrt2 / 2.0;

using nativekit::Topology;

// Gives every triangle corners of its own, so each can carry its own UV.
void unshare(NativeMesh& mesh) {
    NativeMesh out;
    out.name = mesh.name;
    out.submeshes = mesh.submeshes;
    out.collision = mesh.collision;
    out.hulls = mesh.hulls;
    out.translucent = mesh.translucent;
    out.lods = mesh.lods;
    out.uvs.resize(mesh.uvs.size());
    for (std::uint32_t index : mesh.indices) {
        out.indices.push_back(static_cast<std::uint32_t>(out.positions.size()));
        out.positions.push_back(mesh.positions[index]);
        if (!mesh.normals.empty()) {
            out.normals.push_back(mesh.normals[index]);
        }
        if (!mesh.tangents.empty()) {
            out.tangents.push_back(mesh.tangents[index]);
        }
        for (std::size_t s = 0; s < mesh.uvs.size(); ++s) {
            if (mesh.uvs[s].size() == mesh.positions.size()) {
                out.uvs[s].push_back(mesh.uvs[s][index]);
            }
        }
    }
    out.boundsMin = mesh.boundsMin;
    out.boundsMax = mesh.boundsMax;
    mesh = std::move(out);
}

Vec3 pos(const NativeMesh& m, std::size_t triangle, int corner) {
    return nativekit::toVec(m.positions[m.indices[triangle * 3 + corner]]);
}

// The level unit direction of the longest level edge of a mesh, or world X.
Vec2 longestLevelDirection(const NativeMesh& mesh) {
    double best = 0.0;
    Vec2 direction{1.0, 0.0};
    for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t) {
        for (int c = 0; c < 3; ++c) {
            const Vec3 a = pos(mesh, t, c);
            const Vec3 b = pos(mesh, t, (c + 1) % 3);
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            if (len > kMinLength && len > best && std::abs(b.z - a.z) <= 0.05 * len) {
                best = len;
                direction = {(b.x - a.x) / len, (b.y - a.y) / len};
            }
        }
    }
    return direction;
}

// UVs in metres for the along mode: flat faces get u along the direction and v across it; the others get u along the
// face's level edge, turned to follow the direction, and v up the face.
Float2 alongUv(Vec3 co, Vec3 normal, Vec2 direction) {
    const Vec2 across{-direction.y, direction.x};
    if (std::abs(normal.z) >= kFlatLimit) {
        return {static_cast<float>(co.x * direction.x + co.y * direction.y),
                static_cast<float>(co.x * across.x + co.y * across.y)};
    }
    Vec2 tangent{-normal.y, normal.x};
    const double tl = std::hypot(tangent.x, tangent.y);
    tangent = tl > kMinLength ? Vec2{tangent.x / tl, tangent.y / tl} : direction;
    const double d = tangent.x * direction.x + tangent.y * direction.y;
    const double a = tangent.x * across.x + tangent.y * across.y;
    if (std::abs(d) >= std::abs(a)) {
        if (d < 0.0) {
            tangent = {-tangent.x, -tangent.y};
        }
    } else if (a < 0.0) {
        tangent = {-tangent.x, -tangent.y};
    }
    const Vec3 up0{-normal.z * normal.x, -normal.z * normal.y, 1.0 - normal.z * normal.z};
    const double ul = nativekit::length(up0);
    const Vec3 up = ul > kMinLength ? up0 * (1.0 / ul) : Vec3{0.0, 0.0, 1.0};
    return {static_cast<float>(co.x * tangent.x + co.y * tangent.y), static_cast<float>(co.z * up.z + co.x * up.x + co.y * up.y)};
}

// The opening a door or window object was built for, to know which way its frame runs.
std::optional<Vec2> openingAlong(const BuildPlan& plan, const NativeWorkObject& object) {
    if (object.kind != "door" && object.kind != "window") {
        return std::nullopt;
    }
    for (const FloorBuild& floor : plan.floors) {
        for (const OpeningBuild& o : floor.openings) {
            if (o.id == object.id) {
                const double len = std::hypot(o.tangent.x, o.tangent.y);
                if (len > kMinLength) {
                    return Vec2{o.tangent.x / len, o.tangent.y / len};
                }
            }
        }
    }
    return std::nullopt;
}

// Grain: u along the longest edge of each planar face, v across it.
void grainUvs(NativeMesh& mesh) {
    const Topology topo = nativekit::makeTopology(mesh);
    const std::vector<std::uint32_t> region = nativekit::planarRegions(topo);
    const std::size_t regions = region.empty() ? 0 : *std::max_element(region.begin(), region.end()) + 1;
    struct Longest {
        double length = 0.0;
        Vec3 direction{};
        bool found = false;
    };
    std::vector<Longest> best(regions);
    std::vector<std::map<std::pair<std::uint32_t, std::uint32_t>, int>> counts(regions);
    for (std::size_t t = 0; t < topo.tris.size(); ++t) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = topo.tris[t][c];
            const std::uint32_t b = topo.tris[t][(c + 1) % 3];
            if (a != b) {
                ++counts[region[t]][{std::min(a, b), std::max(a, b)}];
            }
        }
    }
    for (std::size_t r = 0; r < regions; ++r) {
        for (const auto& [edge, n] : counts[r]) {
            if (n != 1) {
                continue;
            }
            const Vec3 d = topo.points[edge.second] - topo.points[edge.first];
            const double len = nativekit::length(d);
            if (len > kMinLength && len > best[r].length) {
                best[r] = {len, d * (1.0 / len), true};
            }
        }
    }
    for (std::size_t t = 0; t < topo.tris.size(); ++t) {
        const Longest& l = best[region[t]];
        for (int c = 0; c < 3; ++c) {
            const Vec3 co = pos(mesh, t, c);
            if (!l.found) {
                mesh.uvs[0][t * 3 + c] = nativekit::projectUv(co, topo.normals[t], std::nullopt);
            } else {
                const Vec3 across = nativekit::cross(topo.normals[t], l.direction);
                mesh.uvs[0][t * 3 + c] = {static_cast<float>(nativekit::dot(co, l.direction)),
                                          static_cast<float>(nativekit::dot(co, across))};
            }
        }
    }
}

// Fills the UV set of an object that has none, in metres.
void makeUvs(const BuildPlan& plan, NativeWorkObject& object) {
    NativeMesh& mesh = object.mesh;
    unshare(mesh);
    if (mesh.uvs.empty()) {
        mesh.uvs.emplace_back();
    }
    mesh.uvs[0].assign(mesh.positions.size(), Float2{});
    const std::size_t triangles = mesh.indices.size() / 3;
    if (object.uv == PartUv::Grain) {
        grainUvs(mesh);
        return;
    }
    const std::optional<Vec2> along = openingAlong(plan, object);
    const Vec2 direction = object.uv == PartUv::Along ? longestLevelDirection(mesh) : Vec2{1.0, 0.0};
    for (std::size_t t = 0; t < triangles; ++t) {
        const Vec3 a = pos(mesh, t, 0);
        const Vec3 b = pos(mesh, t, 1);
        const Vec3 c = pos(mesh, t, 2);
        const Vec3 n = nativekit::triangleNormal(a, b, c);
        for (int k = 0; k < 3; ++k) {
            const Vec3 co = pos(mesh, t, k);
            mesh.uvs[0][t * 3 + k] =
                object.uv == PartUv::Along ? alongUv(co, n, direction) : nativekit::projectUv(co, n, along);
        }
    }
}

class UvsStep final : public NativeStep {
public:
    std::string_view id() const override { return "uvs"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kUvsOrder; }

    Status run(NativeBuildContext& context) const override {
        const BuildPlan& plan = *context.input->plan;
        nativekit::SlotLooks looks(plan);
        std::optional<nativekit::SurfacePlacements> placements;
        if (context.input->project != nullptr && !context.input->project->plan.surfaceUvs.empty()) {
            placements.emplace(plan, *context.input->project, context.input->projectFolder);
        }
        for (NativeWorkObject& object : context.objects) {
            if (nativekit::stopped(context)) {
                return fail(ErrorCode::Cancelled, "The build was cancelled.");
            }
            NativeMesh& mesh = object.mesh;
            if (mesh.positions.empty()) {
                continue;
            }
            const bool has = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
            if (!has) {
                makeUvs(plan, object);
            }
            if (placements && placements->has(object.object)) {
                unshare(mesh);
                placements->apply(object, looks);
            }
            scaleToTiles(mesh, looks);
        }
        return {};
    }

private:
    // Each corner is scaled once: a vertex shared by two slots keeps the first slot's tile.
    static void scaleToTiles(NativeMesh& mesh, nativekit::SlotLooks& looks) {
        std::vector<bool> done(mesh.positions.size(), false);
        for (const NativeSubmesh& sub : mesh.submeshes) {
            const nativekit::SlotLook& look = looks.of(sub.slot);
            for (std::uint32_t k = sub.firstIndex; k < sub.firstIndex + sub.indexCount; ++k) {
                const std::uint32_t v = mesh.indices[k];
                if (!done[v]) {
                    mesh.uvs[0][v] = nativekit::metresToTile(look, mesh.uvs[0][v]);
                    done[v] = true;
                }
            }
        }
    }
};

const NativeStepRegistrar kUvsRegistrar(std::make_unique<UvsStep>());

}

}
