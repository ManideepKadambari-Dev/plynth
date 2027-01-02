#pragma once

#include "../Status.h"
#include "NativeMesh.h"
#include "NativeScene.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0. Writes a NativeScene as binary glTF 2.0 with Plynth's own writer (nlohmann json and the raw buffer), in memory, then to the file through a temporary
// file and a rename. Each unique mesh is written once; every instance is a node that names it, so a repeated item
// costs one mesh. Axes: Plynth world (x, y, z) is written as glTF (x, z, -y), metres. Normals and tangents are
// written as they are, UV set n as TEXCOORD_n, indices as 32 bit. Images are the library files' own bytes, never
// re-encoded or resized.
//
// Plynth extras (read back by GlbReader.h, so a GLB round trip gives an equal scene):
//   asset.extras.plynth   {"format": "plynth-glb", "version": 1, "building", "floors": [{"id", "name", "elevation",
//                          "top"}], "others": [assembly components], "glow": [...], "tags": [...]}
//   node.extras           {"plynth_object", "plynth_kind", "plynth_id", "plynth_floor", "plynth_group",
//                          "plynth_interior", "plynth_materials", "plynth_custom_data", "plynth_tags",
//                          "plynth_distance": [min, max], "plynth_opening": {"id", "hinge", "open_angle", "door"},
//                          "plynth_library": {"asset", "variant", "key"}}, each only when set
//   mesh.extras           {"plynth_hash", "plynth_collision": "ucx" | "box" | "convex" | "none",
//                          "plynth_hulls": [accessor index of each hull's points], "plynth_translucent",
//                          "plynth_lods": [{"indices": accessor, "submeshes": [[first, count, slot]], "error"}]}
//   primitive             one per submesh; its material is what the first placement of the mesh shows (SceneMaterials.h).
//                          extras {"plynth_slot"}. Without the extras a placement that shows other materials names a mesh
//                          entry of its own over the same points, and every part slot is a material of its own
//   material.extras       {"plynth_key", "plynth_slot", "plynth_library", "plynth_tile_size", "plynth_hash",
//                          "plynth_textures": [library texture entries, as in the library manifest]}
// A plain export may leave the extras out (GlbWriteOptions::extras); the build file and the link always keep them.
// Without them a prop with a cull distance still has it, as {"plynth_cull_distance": metres} in its node's extras.

inline constexpr std::string_view kPlynthGlbFormat = "plynth-glb";
inline constexpr int kPlynthGlbVersion = 1;

// The colour layers of a mesh (NativeMesh.h) as vertex attributes of our own, each a float VEC4. A glTF viewer multiplies
// the base colour by COLOR_0, so a mask in there would tint the building; a name that starts with "_" is one glTF leaves
// to the application, and Blender reads it as an attribute of the mesh.
inline constexpr std::string_view kGlbShapeAttribute = "_PLYNTH_SHAPE";
inline constexpr std::string_view kGlbWeatheringAttribute = "_PLYNTH_WEATHERING";

struct GlbWriteOptions {
    bool embedTextures = true;      // images inside the file; false points at the files by relative URI
    bool extras = true;             // the Plynth extras above
    bool lods = false;              // write NativeMesh::lods as MSFT_lod; full detail level 0 is always written
    bool gpuInstancing = false;     // EXT_mesh_gpu_instancing for meshes placed more than once, instead of a node each
    bool collision = false;         // hulls as extra nodes UCX_<mesh>_<NN> (an engine file); extras keep them anyway
    // A folder beside the file that holds the data of each bigger library mesh in a file of its own, named by what is in
    // it, so a change of the building writes none of its furniture again. The glTF names them as buffers by relative URI.
    // Files neither this nor the last written GLB names are removed. Empty: everything goes into the one file. Only
    // writeGlb follows it, and the folder must hold nothing else.
    std::string meshFolder;
};

// Writes the scene to a file. CannotWrite, or InvalidValue when an instance names a mesh that is not there.
Status writeGlb(const NativeScene& scene, const std::filesystem::path& file, const GlbWriteOptions& options = {});

// Writes the scene into memory, for the 3D view and the tests.
struct GlbBytes {
    Status status;
    std::vector<std::byte> bytes;
};
GlbBytes writeGlbToMemory(const NativeScene& scene, const GlbWriteOptions& options = {});

// Where one vertex stream of a mesh lies inside a GLB's binary chunk, so a reader that knows the layout (the Plynth
// Link plugin) copies it without parsing glTF. Offsets count from the start of the file.
struct GlbStream {
    // "position", "normal", "tangent", "uv0", "uv1", "index", "hull_<n>", "lod<n>_index", "colour" and "shape". "colour"
    // is what the engine takes as the mesh's vertex colours: the painted weathering when the mesh has it, else the baked
    // wear. "shape" is the baked wear of a mesh that has both. In the two alpha is 0 on every point.
    std::string name;
    std::uint64_t offset = 0;
    std::uint64_t length = 0;       // bytes
    std::uint32_t count = 0;        // elements
    std::string type;               // "f32x3", "f32x4", "f32x2" or "u32"

    bool operator==(const GlbStream&) const = default;
};

struct GlbMeshFile {
    Status status;
    std::vector<GlbStream> streams;
};

// Writes one mesh alone as a GLB with no materials (primitives name their slot in extras), its streams packed one
// after another, and gives their places. The link's per mesh files (LinkBundle.h), named by hash, so an unchanged
// mesh is never written again.
GlbMeshFile writeMeshGlb(const NativeMesh& mesh, const std::filesystem::path& file);

}
