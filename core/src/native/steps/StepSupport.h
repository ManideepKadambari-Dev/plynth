#pragma once

#include "../NativeGeometry.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/native/MeshBuilder.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

// Helpers shared by the native build steps of the shell (walls, slabs, rooms, stairs, roofs, parts).
namespace plynth::nativesteps {

inline constexpr double kUpright = 0.25;        // meshes.UPRIGHT
inline constexpr double kAxisTolerance = 0.01;  // meshes.AXIS_TOLERANCE

// The materials of a floor of the plan, or null.
inline const FloorMaterials* materialsOf(const BuildPlan& plan, const Id& floor)
{
    for (const FloorMaterials& m : plan.floorMaterials) {
        if (m.floor == floor) return &m;
    }
    return nullptr;
}

// The slot of a ring edge: the wall's face slot for a side face, the wall top slot for an end face.
inline std::string edgeSlotOf(const WallEdge& edge, const FloorMaterials* materials)
{
    if (!materials) return std::string(edge.side ? kExteriorWallSlot : kWallTopSlot);
    if (!edge.side) return materials->wallTopSlot.empty() ? std::string(kWallTopSlot) : materials->wallTopSlot;
    for (const WallFaceMaterial& face : materials->wallFaces) {
        if (face.wall == edge.wall && face.room == edge.room) return face.slot;
    }
    return std::string(kExteriorWallSlot);
}

// Adds a problem to the build.
inline void addProblem(NativeBuildContext& context, std::string code, BuildSeverity severity, std::string message, const Id& floor,
                       const Id& object, std::string_view step)
{
    BuildProblem problem;
    problem.code = std::move(code);
    problem.severity = severity;
    problem.message = std::move(message);
    problem.floor = floor;
    problem.object = object;
    problem.step = std::string(step);
    context.problems.push_back(std::move(problem));
}

// The UV of a point of a face in metres on the world plane the face's normal is closest to (meshes.project_face without a
// level direction): X and Y for faces that look up or down, Y and Z for faces that look along X, X and Z for the rest,
// and an upright face that is not square to an axis on its own level direction with v the height.
inline Vec2 projectedUv(Vec3 p, Vec3 normal)
{
    const double ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
    if (az <= kUpright) {
        const double level = std::hypot(normal.x, normal.y);
        if (level > 1e-9 && std::min(ax, ay) / level > kAxisTolerance) {
            double tx = -normal.y / level;
            double ty = normal.x / level;
            if (tx < 0.0 || (std::fabs(tx) < 1e-9 && ty < 0.0)) {
                tx = -tx;
                ty = -ty;
            }
            return {p.x * tx + p.y * ty, p.z};
        }
    }
    if (az >= ax && az >= ay) return {p.x, p.y};
    if (ax >= ay) return {p.y, p.z};
    return {p.x, p.z};
}

// The unit normal of the triangle a, b, c (zero when it has no area).
inline Vec3 triangleNormal(Vec3 a, Vec3 b, Vec3 c)
{
    return nativegeo::normalized(nativegeo::cross(nativegeo::sub(b, a), nativegeo::sub(c, a)));
}

// Adds a planar polygon with holes as triangles with UVs from uvOf(point, normal). The polygon runs anticlockwise seen
// from the side it faces, or from the side of normal when given.
template <typename UvFn>
void addFaceWithUvs(MeshBuilder& builder, const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes,
                    std::string_view slot, Vec3 normal, UvFn&& uvOf)
{
    const std::vector<std::array<int, 3>> triangles = nativegeo::triangulate(outline, holes, normal);
    std::vector<Vec3> points = outline;
    for (const auto& hole : holes) points.insert(points.end(), hole.begin(), hole.end());
    std::vector<Vec3> out;
    std::vector<Vec2> uvs;
    for (const auto& t : triangles) {
        const Vec3 a = points[static_cast<std::size_t>(t[0])];
        const Vec3 b = points[static_cast<std::size_t>(t[1])];
        const Vec3 c = points[static_cast<std::size_t>(t[2])];
        const Vec3 n = triangleNormal(a, b, c);
        for (const Vec3& p : {a, b, c}) {
            out.push_back(p);
            uvs.push_back(uvOf(p, n));
        }
    }
    builder.addTrianglesUv(out, uvs, slot);
}

// Starts a work object.
inline NativeWorkObject workObject(std::string object, std::string kind, const Id& id, const Id& floor, std::string group, bool interior,
                                   NativeMesh mesh)
{
    NativeWorkObject w;
    w.object = std::move(object);
    w.kind = std::move(kind);
    w.id = id;
    w.floor = floor;
    w.group = std::move(group);
    w.interior = interior;
    w.mesh = std::move(mesh);
    return w;
}

// Finds the work object of a kind and id.
inline const NativeWorkObject* findObject(const NativeBuildContext& context, std::string_view kind, const Id& id)
{
    for (const NativeWorkObject& o : context.objects) {
        if (o.kind == kind && o.id == id) return &o;
    }
    return nullptr;
}

// Gives every point without a UV (NaN) the UV uvOf(point, face normal) says. Makes the UV set when there is none.
template <typename UvFn>
void fillUvGaps(NativeMesh& mesh, UvFn&& uvOf)
{
    if (mesh.uvs.empty()) mesh.uvs.emplace_back(mesh.positions.size(), Float2{std::nanf(""), std::nanf("")});
    std::vector<Float2>& uvs = mesh.uvs.front();
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        Vec3 p[3];
        for (std::size_t k = 0; k < 3; ++k) {
            const Float3& v = mesh.positions[mesh.indices[i + k]];
            p[k] = {v.x, v.y, v.z};
        }
        const Vec3 n = triangleNormal(p[0], p[1], p[2]);
        for (std::size_t k = 0; k < 3; ++k) {
            Float2& uv = uvs[mesh.indices[i + k]];
            if (!std::isnan(uv.x)) continue;
            const Vec2 value = uvOf(p[k], n);
            uv = {static_cast<float>(value.x), static_cast<float>(value.y)};
        }
    }
}

}
