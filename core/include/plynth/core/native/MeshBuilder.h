#pragma once

#include "../BuildGeometry.h"
#include "../BuildParts.h"
#include "../Trim.h"
#include "NativeMesh.h"
#include "NativeScene.h"

#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0. Small helpers every native build step uses to turn core's finished outlines into triangles, in world
// coordinates (BuildGeometry.h). Rings follow BuildGeometry.h: outer anticlockwise, holes clockwise, seen from the
// side the face shows. Each call adds to the mesh and keeps one submesh per slot. UVs are left to the "uvs" step
// unless a call says otherwise; normals to the "normals" step.

// Gathers triangles per slot and turns them into a NativeMesh at the end.
class MeshBuilder {
public:
    // Adds one planar polygon with holes, triangulated (ear clipping on the face plane), under slot.
    void addFace(const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes, std::string_view slot);

    // Adds a solid raised from bottom to top: the top and bottom faces and a side face per ring edge. sideSlot,
    // when not empty, is used on the sides.
    void addPrism(const std::vector<Vec2>& outline, const std::vector<std::vector<Vec2>>& holes, double bottom,
                  double top, std::string_view slot, std::string_view sideSlot = {});

    // Adds a profile swept along a path (Trim.h Sweep): a quad strip between each pair of sections, capped at the
    // ends when not closed.
    void addSweep(const Sweep& sweep, std::string_view slot);

    // Adds every prism, face and sweep of a build part. A shell part is made by its shell type instead.
    void addPart(const BuildPart& part);

    // Adds ready triangles (three points each) under slot.
    void addTriangles(const std::vector<Vec3>& points, std::string_view slot);

    // The same with a UV for every point.
    void addTrianglesUv(const std::vector<Vec3>& points, const std::vector<Vec2>& uvs, std::string_view slot);

    // True when nothing was added.
    bool empty() const;

    // The mesh, in world coordinates, with flat normals per face and no UVs. name becomes NativeMesh::name. The
    // builder is empty afterwards.
    NativeMesh take(std::string name);

    // The same, but when only some points were given UVs the others keep NaN in uvs[0] for the caller to fill. With no
    // UV given at all uvs stays empty.
    NativeMesh takeKeepingUvGaps(std::string name);

private:
    struct Slot {
        std::string name;
        std::vector<Vec3> points; // three per triangle
        std::vector<Vec2> uvs;    // empty, or one per point once any point has one (NaN for those without)
    };

    Slot& slot(std::string_view name);
    NativeMesh build(std::string name, bool keepGaps);
    std::deque<Slot> slots_; // a deque so a slot reference stays valid while another slot is added
};

// Moves a world mesh so its pivot is at origin: the positions become relative to it and the matrix that puts it
// back is returned. Used so equal parts at different places get equal hashes.
NativeMatrix moveMeshToPivot(NativeMesh& mesh, Vec3 origin, double rotationZRadians = 0.0);

}
