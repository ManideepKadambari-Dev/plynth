#include "AssetHulls.h"

#include "GlbInternal.h"
#include "steps/MeshShapes.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth::convert {

namespace {

// What a part name says about a collision shape.
struct ShapeName {
    bool shape = false;  // a shape of a game engine, never shown
    bool solid = false;  // a hull can stand for it
    bool drawn = false;  // the author drew it as a convex mesh, so it must be one
};

// Reads a part name: Unreal's prefixes and Godot's endings, without the number a repeated name got.
ShapeName shapeName(std::string name)
{
    ShapeName out;
    for (const std::string_view prefix : {"ucx_", "mcdcx_", "ubx_", "usp_", "ucp_", "mcdsp_", "mcdbx_", "mcdcp_"}) {
        if (name.rfind(prefix, 0) != 0) continue;
        out.shape = out.solid = true;
        out.drawn = prefix == "ucx_" || prefix == "mcdcx_";
        return out;
    }
    const std::size_t digits = name.find_last_not_of("0123456789");
    if (digits != std::string::npos && digits + 1 < name.size() && name[digits] == '_') name.erase(digits);
    const auto endsWith = [&](std::string_view ending) {
        return name.size() > ending.size() && name.compare(name.size() - ending.size(), ending.size(), ending) == 0;
    };
    if (endsWith("_convcolonly")) out.shape = out.solid = out.drawn = true;
    else if (endsWith("_colonly")) out.shape = true;
    return out;
}

// The inverse of a matrix that moves, turns and scales. False when it is flat.
bool inverted(const NativeMatrix& m, NativeMatrix& out)
{
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::fabs(det) < 1e-15) return false;
    out = kNativeIdentity;
    out[0] = (e * i - f * h) / det;
    out[4] = (c * h - b * i) / det;
    out[8] = (b * f - c * e) / det;
    out[1] = (f * g - d * i) / det;
    out[5] = (a * i - c * g) / det;
    out[9] = (c * d - a * f) / det;
    out[2] = (d * h - e * g) / det;
    out[6] = (b * g - a * h) / det;
    out[10] = (a * e - b * d) / det;
    for (std::size_t row = 0; row < 3; ++row) out[12 + row] = -(out[row] * m[12] + out[4 + row] * m[13] + out[8 + row] * m[14]);
    return true;
}

// Takes the meshes no part shows out of the scene.
void dropUnused(NativeScene& scene)
{
    std::vector<NativeMesh> kept;
    std::vector<std::size_t> place(scene.meshes.size(), scene.meshes.size());
    for (NativeInstance& inst : scene.instances) {
        if (inst.mesh >= place.size()) continue;
        std::size_t& at = place[inst.mesh];
        if (at == place.size()) {
            at = kept.size();
            kept.push_back(std::move(scene.meshes[inst.mesh]));
        }
        inst.mesh = at;
    }
    scene.meshes = std::move(kept);
}

}

void takeCollisionShapes(NativeScene& scene)
{
    std::vector<NativeInstance> parts;
    std::vector<NativeInstance> shapes;
    for (const NativeInstance& inst : scene.instances) (shapeName(inst.object).shape ? shapes : parts).push_back(inst);
    if (shapes.empty() || parts.empty()) return;

    NativeMatrix back{};
    bool usable = inverted(parts.front().transform, back);
    std::vector<std::vector<Float3>> hulls;
    for (const NativeInstance& inst : shapes) {
        if (!usable) break;
        const ShapeName name = shapeName(inst.object);
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const double across = std::hypot(mesh.boundsMax.x - mesh.boundsMin.x, mesh.boundsMax.y - mesh.boundsMin.y, mesh.boundsMax.z - mesh.boundsMin.z);
        usable = name.solid && (!name.drawn || nativecollision::isConvexSolid(mesh, across * 0.01));
        if (!usable) break;
        const NativeMatrix toPart = glbi::multiply(back, inst.transform);
        std::vector<Float3> hull = nativecollision::hullShape(mesh);
        for (Float3& p : hull) {
            const std::array<double, 3> q = glbi::transformPoint(toPart, p.x, p.y, p.z);
            p = {static_cast<float>(q[0]), static_cast<float>(q[1]), static_cast<float>(q[2])};
        }
        usable = !hull.empty();
        hulls.push_back(std::move(hull));
    }
    scene.instances = std::move(parts);
    if (usable) {
        // A mesh other parts share stays as it is: the shapes belong to the first part alone.
        NativeMesh first = scene.meshes[scene.instances.front().mesh];
        first.hulls = std::move(hulls);
        setMeshHash(first);
        scene.instances.front().mesh = addSceneMesh(scene, std::move(first));
    }
    dropUnused(scene);
}

void dropOwnShapes(NativeScene& scene)
{
    for (NativeMesh& mesh : scene.meshes) {
        if (mesh.hulls.empty()) continue;
        mesh.hulls.clear();
        setMeshHash(mesh);
    }
}

}
