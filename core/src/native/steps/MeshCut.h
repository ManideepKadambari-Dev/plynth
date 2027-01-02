#pragma once

#include "plynth/core/native/NativeMesh.h"
#include "plynth/core/native/NativeScene.h"

#include <string>
#include <vector>

// Cutting a mesh into the triangles one wants and joining meshes placed in the world into one, for the export steps that
// sort the faces of a building (interior_split.cpp, exterior_only.cpp).
namespace plynth::nativecut {

// A point moved by a placement.
Float3 moved(const NativeMatrix& matrix, Float3 point);

// The triangles of level 0 whose entry in chosen is set (one entry for each triangle, in index order), on their own with
// only the vertices they use. Slots keep their order, empty ones go, the simpler versions are dropped, collision stays.
// A caller that changes the result itself passes false for hashed and works out the hash after.
NativeMesh pickTriangles(const NativeMesh& mesh, const std::vector<char>& chosen, bool hashed = true);

// The materials of an instance for a piece cut from its mesh: each slot of the piece keeps the material the whole mesh had
// for it.
std::vector<std::string> materialsFor(const NativeMesh& whole, const std::vector<std::string>& materials, const NativeMesh& piece);

// Joins meshes into one: each added mesh is moved by its placement first, so the result is in world coordinates. Slots are
// kept in the order of first use. The painted weathering and the baked wear stay, clean and neutral where a mesh has none.
// The second UV set and the simpler versions are not carried.
class MeshJoin {
public:
    // Adds the triangles of mesh whose entry in chosen is set, or all when chosen is empty.
    void add(const NativeMesh& mesh, const NativeMatrix& placement, const std::vector<char>& chosen = {});
    // Adds one triangle of three points with one normal and a UV for each, in a slot.
    void addTriangle(const std::string& slot, const Float3 (&points)[3], Float3 normal, const Float2 (&uv)[3]);
    bool empty() const { return slots_.empty(); }
    // The joined mesh, hashed, with the given name and no collision.
    NativeMesh finish(const std::string& name) const;

private:
    struct Run {
        std::string slot;
        std::vector<std::uint32_t> indices;
    };
    Run& run(const std::string& slot);

    std::vector<Float3> positions_;
    std::vector<Float4> wear_;
    bool worn_ = false; // an added mesh has the baked wear, so the joined one gets the layer
    std::vector<Float3> normals_;
    std::vector<Float2> uvs_;
    std::vector<Float4> weathering_;
    bool painted_ = false; // an added mesh has painted weathering, so the joined one gets the layer
    std::vector<Run> slots_;
};

}
