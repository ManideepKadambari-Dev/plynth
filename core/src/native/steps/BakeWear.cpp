#include "BakeWear.h"

#include "../KeptWork.h"
#include "ExportState.h"

#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/SceneMaterials.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <optional>
#include <unordered_map>

namespace plynth {

namespace nativewear {

namespace {

struct V3 {
    double x = 0.0, y = 0.0, z = 0.0;
};

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(V3 a) { return std::sqrt(dot(a, a)); }
V3 unit(V3 a)
{
    const double l = length(a);
    return l > 1e-300 ? a * (1.0 / l) : V3{};
}

V3 toV(Float3 p) { return {p.x, p.y, p.z}; }

}

// The directions of a hemisphere (z up) spread evenly and weighted towards the pole, the same every time.
std::vector<std::array<double, 3>> hemisphere(int count)
{
    std::vector<std::array<double, 3>> out;
    const double golden = std::numbers::pi * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < count; ++i) {
        const double index = i + 0.5;
        const double radius = std::sqrt(index / count);
        const double angle = index * golden;
        const double z = std::sqrt(std::max(0.0, 1.0 - radius * radius));
        out.push_back({radius * std::cos(angle), radius * std::sin(angle), z});
    }
    return out;
}

// The occlusion value from the distances of the rays (negative for a ray that hit nothing): 1 when every ray is free, less
// for every ray that hits, by how close the hit is.
double occlusion(const std::vector<double>& distances, double limit)
{
    if (distances.empty()) return 1.0;
    double sum = 0.0;
    for (const double d : distances) sum += d >= 0.0 && d < limit ? 1.0 - d / limit : 0.0;
    return 1.0 - sum / static_cast<double>(distances.size());
}

// The thickness value from the distance a ray into the surface travels to the far side (negative for none within the
// limit): the distance over the limit, at most 1.
double thickness(double distance, double limit)
{
    return distance < 0.0 ? 1.0 : std::min(distance / limit, 1.0);
}

// The edge value from the signed bend of the sharpest edge at a point in radians (positive for a convex edge, negative for a
// concave corner): 0.5 for a flat point.
double edgeValue(double angle)
{
    const double bend = std::fabs(angle) < kFlatAngle ? 0.0 : angle;
    return 0.5 + 0.5 * std::clamp(bend / kFullAngle, -1.0, 1.0);
}

namespace {

struct Triangle {
    V3 a, b, c;
};

struct Node {
    float lo[3];
    float hi[3];
    int first = 0;  // a leaf: its first triangle in the order; else the first of two children
    int count = 0;  // 0 for an inner node
};

}

namespace {

// The triangles of the baked meshes in one space, in a tree that answers the nearest hit of a ray.
class Tree {
public:
    // Builds the tree from triangles.
    explicit Tree(std::vector<std::array<Float3, 3>> triangles)
    {
        tris_.reserve(triangles.size());
        for (const auto& t : triangles) tris_.push_back({toV(t[0]), toV(t[1]), toV(t[2])});
        order_.resize(tris_.size());
        for (std::size_t i = 0; i < order_.size(); ++i) order_[i] = static_cast<int>(i);
        centres_.resize(tris_.size());
        for (std::size_t i = 0; i < tris_.size(); ++i) centres_[i] = (tris_[i].a + tris_[i].b + tris_[i].c) * (1.0 / 3.0);
        if (!tris_.empty()) {
            nodes_.reserve(tris_.size() / 2 + 4);
            nodes_.emplace_back();
            build(0, 0, static_cast<int>(tris_.size()));
        }
    }

    bool empty() const { return tris_.empty(); }

    // The distance to the nearest triangle a ray meets within the limit, or -1 for none.
    double cast(V3 origin, V3 direction, double limit) const
    {
        if (tris_.empty()) return -1.0;
        const V3 inv{direction.x != 0.0 ? 1.0 / direction.x : 1e300, direction.y != 0.0 ? 1.0 / direction.y : 1e300,
                     direction.z != 0.0 ? 1.0 / direction.z : 1e300};
        double best = limit;
        bool found = false;
        int stack[96];
        int top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const Node& node = nodes_[static_cast<std::size_t>(stack[--top])];
            if (!hitsBox(node, origin, inv, best)) continue;
            if (node.count > 0) {
                for (int k = 0; k < node.count; ++k) {
                    const double d = hitTriangle(tris_[static_cast<std::size_t>(order_[static_cast<std::size_t>(node.first + k)])], origin, direction);
                    if (d >= 0.0 && d < best) {
                        best = d;
                        found = true;
                    }
                }
            } else if (top < 94) {
                stack[top++] = node.first;
                stack[top++] = node.first + 1;
            }
        }
        return found ? best : -1.0;
    }

private:
    static bool hitsBox(const Node& n, V3 o, V3 inv, double limit)
    {
        double t0 = 0.0, t1 = limit;
        const double lo[3] = {n.lo[0], n.lo[1], n.lo[2]};
        const double hi[3] = {n.hi[0], n.hi[1], n.hi[2]};
        const double origin[3] = {o.x, o.y, o.z};
        const double invs[3] = {inv.x, inv.y, inv.z};
        for (int axis = 0; axis < 3; ++axis) {
            double a = (lo[axis] - origin[axis]) * invs[axis];
            double b = (hi[axis] - origin[axis]) * invs[axis];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            if (t0 > t1) return false;
        }
        return true;
    }

    static double hitTriangle(const Triangle& t, V3 o, V3 d)
    {
        const V3 e1 = t.b - t.a;
        const V3 e2 = t.c - t.a;
        const V3 p = cross(d, e2);
        const double det = dot(e1, p);
        if (std::fabs(det) < 1e-14) return -1.0;
        const double inv = 1.0 / det;
        const V3 s = o - t.a;
        const double u = dot(s, p) * inv;
        if (u < 0.0 || u > 1.0) return -1.0;
        const V3 q = cross(s, e1);
        const double v = dot(d, q) * inv;
        if (v < 0.0 || u + v > 1.0) return -1.0;
        const double distance = dot(e2, q) * inv;
        return distance > 0.0 ? distance : -1.0;
    }

    // Builds the node at index from the triangles first to last of the order.
    void build(std::size_t index, int first, int last)
    {
        float lo[3] = {1e30f, 1e30f, 1e30f};
        float hi[3] = {-1e30f, -1e30f, -1e30f};
        double clo[3] = {1e300, 1e300, 1e300};
        double chi[3] = {-1e300, -1e300, -1e300};
        for (int i = first; i < last; ++i) {
            const std::size_t t = static_cast<std::size_t>(order_[static_cast<std::size_t>(i)]);
            for (const V3& p : {tris_[t].a, tris_[t].b, tris_[t].c}) {
                const double v[3] = {p.x, p.y, p.z};
                for (int axis = 0; axis < 3; ++axis) {
                    lo[axis] = std::min(lo[axis], static_cast<float>(v[axis]) - 1e-6f);
                    hi[axis] = std::max(hi[axis], static_cast<float>(v[axis]) + 1e-6f);
                }
            }
            const double c[3] = {centres_[t].x, centres_[t].y, centres_[t].z};
            for (int axis = 0; axis < 3; ++axis) {
                clo[axis] = std::min(clo[axis], c[axis]);
                chi[axis] = std::max(chi[axis], c[axis]);
            }
        }
        Node node;
        for (int axis = 0; axis < 3; ++axis) {
            node.lo[axis] = lo[axis];
            node.hi[axis] = hi[axis];
        }
        int axis = 0;
        for (int a = 1; a < 3; ++a) {
            if (chi[a] - clo[a] > chi[axis] - clo[axis]) axis = a;
        }
        const int n = last - first;
        if (n <= 4 || chi[axis] - clo[axis] <= 0.0) {
            node.first = first;
            node.count = n;
            nodes_[index] = node;
            return;
        }
        const int mid = first + n / 2;
        std::nth_element(order_.begin() + first, order_.begin() + mid, order_.begin() + last, [&](int a, int b) {
            const V3& ca = centres_[static_cast<std::size_t>(a)];
            const V3& cb = centres_[static_cast<std::size_t>(b)];
            const double va = axis == 0 ? ca.x : (axis == 1 ? ca.y : ca.z);
            const double vb = axis == 0 ? cb.x : (axis == 1 ? cb.y : cb.z);
            return va != vb ? va < vb : a < b;
        });
        node.first = static_cast<int>(nodes_.size());
        node.count = 0;
        nodes_.emplace_back();
        nodes_.emplace_back();
        const std::size_t left = static_cast<std::size_t>(node.first);
        nodes_[index] = node;
        build(left, first, mid);
        build(left + 1, mid, last);
    }

    std::vector<Triangle> tris_;
    std::vector<V3> centres_;
    std::vector<int> order_;
    std::vector<Node> nodes_;
};

}

namespace {

struct Key {
    long long x, y, z;
    bool operator==(const Key&) const = default;
};

struct KeyHash {
    std::size_t operator()(const Key& k) const
    {
        return static_cast<std::size_t>(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
    }
};

}

// The signed angle of the sharpest edge at each point of a mesh in radians: positive on a convex edge, negative in a concave
// corner, 0 for a point on no bent edge. Points at one place count as one point.
std::vector<double> edgeAngles(const NativeMesh& mesh)
{
    const std::size_t count = mesh.positions.size();
    std::unordered_map<Key, int, KeyHash> welded;
    std::vector<int> weld(count);
    int welds = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const Float3& p = mesh.positions[i];
        const Key key{std::llround(p.x * 1e5), std::llround(p.y * 1e5), std::llround(p.z * 1e5)};
        const auto found = welded.emplace(key, welds);
        if (found.second) ++welds;
        weld[i] = found.first->second;
    }
    struct Side {
        std::size_t triangle;
        int opposite;
    };
    std::map<std::pair<int, int>, std::vector<Side>> edges;
    const std::size_t triangles = mesh.indices.size() / 3;
    std::vector<V3> normals(triangles);
    for (std::size_t t = 0; t < triangles; ++t) {
        const std::uint32_t i0 = mesh.indices[t * 3], i1 = mesh.indices[t * 3 + 1], i2 = mesh.indices[t * 3 + 2];
        const V3 a = toV(mesh.positions[i0]);
        normals[t] = unit(cross(toV(mesh.positions[i1]) - a, toV(mesh.positions[i2]) - a));
        const int w[3] = {weld[i0], weld[i1], weld[i2]};
        for (int k = 0; k < 3; ++k) {
            const int p = w[k], q = w[(k + 1) % 3], other = w[(k + 2) % 3];
            if (p == q) continue;
            edges[{std::min(p, q), std::max(p, q)}].push_back({t, other});
        }
    }
    std::vector<V3> place(static_cast<std::size_t>(welds));
    for (std::size_t i = 0; i < count; ++i) place[static_cast<std::size_t>(weld[i])] = toV(mesh.positions[i]);
    std::vector<double> sharpest(static_cast<std::size_t>(welds), 0.0);
    for (const auto& [edge, sides] : edges) {
        if (sides.size() < 2) continue;
        const V3& n1 = normals[sides[0].triangle];
        const V3& n2 = normals[sides[1].triangle];
        double angle = std::acos(std::clamp(dot(n1, n2), -1.0, 1.0));
        const V3 onEdge = place[static_cast<std::size_t>(edge.first)];
        const V3 beyond = place[static_cast<std::size_t>(sides[1].opposite)];
        if (dot(n1, beyond - onEdge) >= 0.0) angle = -angle;
        for (const int w : {edge.first, edge.second}) {
            double& best = sharpest[static_cast<std::size_t>(w)];
            if (std::fabs(angle) > std::fabs(best)) best = angle;
        }
    }
    std::vector<double> out(count);
    for (std::size_t i = 0; i < count; ++i) out[i] = sharpest[static_cast<std::size_t>(weld[i])];
    return out;
}

namespace {

// The triangles of a placed mesh in world space.
void addWorldTriangles(const NativeMesh& mesh, const NativeMatrix& m, const std::vector<char>& skipSlot,
                       std::vector<std::array<Float3, 3>>& out)
{
    const auto moved = [&](std::uint32_t i) {
        const Float3& p = mesh.positions[i];
        return Float3{static_cast<float>(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), static_cast<float>(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
                      static_cast<float>(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
    };
    for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
        if (skipSlot[s]) continue;
        const NativeSubmesh& sub = mesh.submeshes[s];
        for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
            out.push_back({moved(mesh.indices[at]), moved(mesh.indices[at + 1]), moved(mesh.indices[at + 2])});
        }
    }
}

// The wear layer of one placed mesh: for each point, occlusion from rays out of the surface, thickness from a ray into it
// and the edge value from its sharpest edge.
std::vector<Float4> bakeMesh(const NativeMesh& mesh, const NativeMatrix& m, const Tree& tree)
{
    const std::size_t count = mesh.positions.size();
    std::vector<Float4> out(count, Float4{1.0f, 0.5f, 1.0f, 1.0f});
    const std::vector<double> angles = edgeAngles(mesh);
    const std::vector<std::array<double, 3>> local = hemisphere(kRays);
    std::vector<V3> world(count), normals(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Float3& p = mesh.positions[i];
        world[i] = {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                    m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
        const Float3& n = mesh.normals[i];
        normals[i] = unit(V3{m[0] * n.x + m[4] * n.y + m[8] * n.z, m[1] * n.x + m[5] * n.y + m[9] * n.z, m[2] * n.x + m[6] * n.y + m[10] * n.z});
    }
    tbb::parallel_for(std::size_t(0), count, [&](std::size_t i) {
        double ao = 1.0;
        double thick = 1.0;
        const V3 n = normals[i];
        if (!tree.empty() && length(n) > 0.0) {
            const V3 helper = std::fabs(n.z) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
            const V3 tangent = unit(cross(helper, n));
            const V3 bitangent = cross(n, tangent);
            const V3 origin = world[i] + n * kOffset;
            std::vector<double> distances;
            distances.reserve(local.size());
            for (const auto& d : local) {
                const V3 direction = tangent * d[0] + bitangent * d[1] + n * d[2];
                distances.push_back(tree.cast(origin, direction, kAoDistance));
            }
            ao = occlusion(distances, kAoDistance);
            thick = thickness(tree.cast(world[i] - n * kOffset, n * -1.0, kThicknessLimit), kThicknessLimit);
        }
        out[i] = Float4{static_cast<float>(ao), static_cast<float>(edgeValue(angles[i])), static_cast<float>(thick), 1.0f};
    });
    return out;
}

}

}

namespace {

namespace fs = std::filesystem;

constexpr int kBakeOrder = 90;

// With the bake wear choice on, gives every mesh of the export a colour layer from its real shape. Red holds ambient occlusion
// (corners, under sills, behind frames), green the edge (convex edges above 0.5, concave corners below), blue the thickness,
// alpha 1. The engine material reads the layer to put dirt in the real corners and wear on the real edges. A mesh the bake
// does not read, one placed more than once or a kit piece or a library part of an engine link, gets the neutral layer, so a
// joined mesh never has a layer on only part of it.
class BakeWearStep : public NativeStep {
public:
    std::string_view id() const override { return "bake_wear"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kBakeOrder; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->bakeWear) return {};
        NativeScene& scene = context.scene;
        std::vector<std::vector<std::size_t>> instancesOf(scene.meshes.size());
        for (std::size_t i = 0; i < scene.instances.size(); ++i) {
            if (scene.instances[i].mesh < scene.meshes.size()) instancesOf[scene.instances[i].mesh].push_back(i);
        }
        const SceneMaterials shown(scene);
        std::vector<char> baked(scene.meshes.size(), 0);
        std::vector<std::array<Float3, 3>> triangles;
        // Every baked mesh can shade every other, so the layers of an earlier export hold only for the same meshes at the
        // same places with the same see-through faces.
        keptwork::Packer inputs;
        inputs.text("wear 1");
        bool hashed = true;
        long long objects = 0;
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            const NativeMesh& mesh = scene.meshes[m];
            if (instancesOf[m].size() != 1 || mesh.positions.empty() || mesh.normals.size() != mesh.positions.size()) continue;
            const NativeInstance& inst = scene.instances[instancesOf[m][0]];
            if (inst.kind == "kit" || inst.kind == "light" || inst.group == "far" || (state->link && inst.library)) continue;
            baked[m] = 1;
            ++objects;
            hashed = hashed && !mesh.hash.empty();
            inputs.text(mesh.hash);
            inputs.value(inst.transform);
            if (mesh.translucent) continue;
            std::vector<char> skip(mesh.submeshes.size(), 0);
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                skip[s] = shown.seesThrough(shown.ofInstance(inst, mesh, s)) ? 1 : 0;
            }
            inputs.list(skip);
            nativewear::addWorldTriangles(mesh, inst.transform, skip, triangles);
        }
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
        long long rays = 0;
        long long vertices = 0;
        const bool empty = triangles.empty();
        const fs::path keptFile = state->work.empty() || !hashed ? fs::path() : state->work / "kept" / (state->link ? "wear_link.bin" : "wear_plain.bin");
        if (!takeKept(scene, baked, keptFile, inputs.bytes)) {
            const nativewear::Tree tree(std::move(triangles));
            for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
                if (!baked[m]) continue;
                NativeMesh& mesh = scene.meshes[m];
                mesh.colours = nativewear::bakeMesh(mesh, scene.instances[instancesOf[m][0]].transform, tree);
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
            }
            keep(scene, baked, keptFile, inputs.bytes);
        }
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            if (baked[m]) vertices += static_cast<long long>(scene.meshes[m].positions.size());
        }
        if (!empty) rays = vertices * (nativewear::kRays + 1);
        // The library's meshes are most of a building's data, so the hashes are worked out side by side.
        tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) {
            NativeMesh& mesh = scene.meshes[m];
            if (!baked[m]) mesh.colours.assign(mesh.positions.size(), Float4{1.0f, 0.5f, 1.0f, 1.0f});
            setMeshHash(mesh);
        });
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
        Json report = Json::object();
        report["layer"] = nativewear::kLayer;
        report["objects"] = objects;
        report["neutral"] = static_cast<long long>(scene.meshes.size()) - objects;
        report["vertices"] = vertices;
        report["rays"] = rays;
        state->sheets["bake_wear"] = std::move(report);
        return {};
    }

private:
    // Gives the baked meshes the layers an earlier export kept for the same inputs. False when there are none.
    static bool takeKept(NativeScene& scene, const std::vector<char>& baked, const fs::path& file, const std::string& inputs)
    {
        const std::optional<std::string> bytes = keptwork::readKept(file, inputs);
        if (!bytes) return false;
        keptwork::Unpacker in(*bytes);
        std::vector<std::vector<Float4>> layers;
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            if (!baked[m]) continue;
            layers.push_back(in.list<Float4>());
            if (layers.back().size() != scene.meshes[m].positions.size()) return false;
        }
        if (!in.finished()) return false;
        std::size_t next = 0;
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            if (baked[m]) scene.meshes[m].colours = std::move(layers[next++]);
        }
        return true;
    }

    // Keeps the layers of the baked meshes for the next export.
    static void keep(const NativeScene& scene, const std::vector<char>& baked, const fs::path& file, const std::string& inputs)
    {
        if (file.empty()) return;
        keptwork::Packer out;
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            if (baked[m]) out.list(scene.meshes[m].colours);
        }
        keptwork::writeKept(file, inputs, out.bytes);
    }
};

const NativeStepRegistrar registrar(std::make_unique<BakeWearStep>());

}

}
