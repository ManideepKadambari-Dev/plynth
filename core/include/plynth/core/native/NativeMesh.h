#pragma once

#include "../BuildGeometry.h"
#include "../ExportAssembly.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0. One mesh made in memory by the native engine or read from a GLB. Metres, Plynth world axes (BuildGeometry.h:
// Z up, X = plan x, Y = -plan y), in the mesh's own frame: an instance's transform places it (NativeScene.h).
// Floats are enough: a 400 m building keeps better than 0.05 mm. The GLB writer turns the axes into glTF's (Y up).
// Full detail always: nothing here is ever reduced to fit a budget.

struct Float2 {
    float x = 0.0f;
    float y = 0.0f;

    bool operator==(const Float2&) const = default;
};

struct Float3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    bool operator==(const Float3&) const = default;
};

struct Float4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    bool operator==(const Float4&) const = default;
};

// A run of triangles that share one material slot. firstIndex and indexCount count indices, so indexCount is
// three times the triangles.
struct NativeSubmesh {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::string slot; // the slot name (MaterialSlots.h); NativeScene maps it to a material

    bool operator==(const NativeSubmesh&) const = default;
};

// A simpler version of a mesh for distance, sharing its vertices: its own indices and submeshes. Export LODs only
// (the export's "lods" switch and the Unreal profile); the 3D view makes its own (ViewScene.h).
struct NativeLod {
    std::vector<std::uint32_t> indices;
    std::vector<NativeSubmesh> submeshes;
    float error = 0.0f; // meshoptimizer's relative error of this level

    bool operator==(const NativeLod&) const = default;
};

struct NativeMesh {
    std::string name;                     // the engine asset name, for example "SM_My_Flat_Shell_f1"
    std::vector<Float3> positions;
    std::vector<Float3> normals;          // one per position
    std::vector<Float4> tangents;         // one per position, w the handedness; empty when not made
    // The baked wear layer "Plynth_Shape" (the bake wear option): red occlusion, green edge, blue thickness, alpha 1.
    // One per position; empty for a mesh that has none.
    std::vector<Float4> colours;
    // The painted weathering layer "Plynth_Weathering" (LookSettings.h): red dirt, green streaks, blue edge wear, alpha
    // 1. One per position; empty for a mesh that has none. GlbWriter.h says how a file carries the two layers.
    std::vector<Float4> weathering;
    // uvs[0] the material UVs (metres over the tile size); the last set of an exported mesh the lightmap UVs. The glass
    // mesh of a building sent to an engine has the marks of its panes in uvs[1] and uvs[2] instead (steps/BuildingGlass.h).
    std::vector<std::vector<Float2>> uvs;
    std::vector<std::uint32_t> indices;   // triangles, anticlockwise seen from outside
    std::vector<NativeSubmesh> submeshes; // cover indices with no gap, in slot order of first use
    std::vector<NativeLod> lods;          // level 1 and on; level 0 is the mesh itself
    // Collision as in ExportAssembly.h: the kind and, for Convex and Ucx, the closed convex hulls in the mesh frame.
    AssemblyCollision collision = AssemblyCollision::None;
    std::vector<std::vector<Float3>> hulls;
    bool translucent = false;
    Float3 boundsMin;
    Float3 boundsMax;
    // 40 lower case hex digits, the same id as AssemblyMesh::hash and the Plynth Link mesh id. Empty until
    // setMeshHash runs.
    std::string hash;

    bool operator==(const NativeMesh&) const = default;
};

// The SHA-1 of a mesh's data, so equal meshes get equal hashes on every machine: the counts, then positions,
// normals, tangents, each UV set, indices, each submesh (first, count, slot bytes), each LOD, the collision kind and
// hulls, then the colour layers a mesh has, all little endian, in that order. The name does not count, so two equal
// parts share one hash.
std::string meshContentHash(const NativeMesh& mesh);

// Works out the bounds and the hash.
void setMeshHash(NativeMesh& mesh);

// Triangles of level 0.
long long meshTriangles(const NativeMesh& mesh);

// The slot names of a mesh in submesh order, one each.
std::vector<std::string> meshSlotNames(const NativeMesh& mesh);

}
