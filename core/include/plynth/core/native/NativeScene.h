#pragma once

#include "../EngineLibrary.h"
#include "../ExportAssembly.h"
#include "../Plan.h"
#include "NativeMesh.h"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0. A built building in memory: every unique mesh once, the materials, and every placement of a mesh as an
// instance. The native build makes it (NativeBuild.h), the GLB writer and reader turn it into a file and back
// (GlbWriter.h, GlbReader.h), the 3D view draws it (ViewScene.h), the Plynth Link hand-off is written from it
// (LinkBundle.h) and nativeSceneToAssembly gives the engine neutral assembly the Python link already reads.

// Column major 4 by 4, as glTF: the last column is the translation in metres, Plynth world axes.
using NativeMatrix = std::array<double, 16>;

inline constexpr NativeMatrix kNativeIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// The matrix of an assembly transform: scale, then rotation (R = Rz * Ry * Rx, ExportAssembly.h), then location.
NativeMatrix nativeMatrix(const AssemblyTransform& transform);

// glTF alpha modes.
enum class NativeAlpha { Opaque, Mask, Blend }; // "opaque", "mask", "blend"

// One material. Textures keep their library files as they are (no re-save, no resize); LibraryTexture carries the
// absolute file, the content hash, the channel role, the colour space, the bits and the size.
struct NativeMaterial {
    std::string key;                       // the materials file key, for example "brick_red", or the slot name for a neutral look
    std::string slot;                      // the slot name meshes use (NativeSubmesh::slot)
    std::string library;                   // the library material or asset id it came from; empty for a neutral look
    std::array<float, 4> baseColour{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    std::array<float, 3> emission{0.0f, 0.0f, 0.0f};
    float emissionStrength = 0.0f;
    NativeAlpha alpha = NativeAlpha::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    double tileSize = 1.0;                 // metres one texture repeat covers (the UVs already hold it)
    std::vector<LibraryTexture> textures;  // roles as in the library: "base_color", "normal", "orm", "emission", ...
    std::string hash;                      // 40 hex digits over every field above and the texture hashes
    // The neutral surface whose look a build slot without a library material shows, for example "Glass"; empty for a library
    // or asset material and for one an export step made. The export takes its class from it. Not part of the hash.
    std::string surface;

    bool operator==(const NativeMaterial&) const = default;
};

// What a door or window instance needs to swing (AssemblyComponent Door and Window).
struct NativeOpening {
    Id opening;
    Vec3 hinge;               // building frame
    double openAngle = 90.0;  // degrees
    bool door = true;

    bool operator==(const NativeOpening&) const = default;
};

// Where a library asset placement came from, so the link finds it in the shared library by key.
struct NativeLibrarySource {
    std::string asset;
    std::string variant;      // libraryVariantName; empty for the plain asset
    std::string key;          // the asset's content key (LibraryGlb.h)

    bool operator==(const NativeLibrarySource&) const = default;
};

// One placement of one mesh.
struct NativeInstance {
    std::size_t mesh = 0;                  // index into NativeScene::meshes
    NativeMatrix transform = kNativeIdentity;
    std::string object;                    // the object name the Blender build would give, for example "f1_w3_Wall"
    std::string kind;                      // plynth_kind
    Id id;                                 // plynth_id
    Id floor;                              // the plan floor; empty for the site
    // The send group as in AssemblyComponent: "shell", "shell_inside", "shell_outside", "openings", "props" or
    // "exterior".
    std::string group;
    bool interior = false;                 // seen only from inside its floor; the 3D view loads it on demand
    std::vector<std::string> materials;    // a material key per submesh; empty text keeps the slot's material
    std::vector<double> customData;        // tint R, G, B, wear, dirt; empty for none
    std::vector<std::string> tags;
    double maxDistance = 0.0;              // metres, 0 for none
    double minDistance = 0.0;
    std::optional<NativeOpening> opening;
    std::optional<NativeLibrarySource> library;

    bool operator==(const NativeInstance&) const = default;
};

// One plan floor, for the 3D view's per floor groups.
struct NativeFloor {
    Id id;
    std::string name;
    double elevation = 0.0;   // metres, the floor's level
    double top = 0.0;         // metres, the top of its ceiling

    bool operator==(const NativeFloor&) const = default;
};

// The project's sun and sky as the build job gives them (BuildJob.h "lighting", resolveLighting): the sun's direction from the
// sun toward the building in Plynth world axes, its energy, azimuth and elevation in degrees; the sky's strength and colours.
// Neither exists in the assembly, so the 3D view and the GLB extras ("lighting") carry them.
struct NativeSun {
    std::array<double, 3> direction{0.0, 0.0, -1.0};
    double energy = 0.0;
    double azimuth = 0.0;
    double elevation = 0.0;

    bool operator==(const NativeSun&) const = default;
};

struct NativeSky {
    double strength = 1.0;
    std::array<double, 3> topColour{0.30, 0.45, 0.75};
    std::array<double, 3> horizonColour{0.75, 0.80, 0.88};

    bool operator==(const NativeSky&) const = default;
};

struct NativeLighting {
    std::optional<NativeSun> sun;
    std::optional<NativeSky> sky;

    bool operator==(const NativeLighting&) const = default;
};

struct NativeScene {
    std::string building;                  // exportFileStem of the project name
    std::vector<NativeMesh> meshes;        // unique by hash
    std::vector<NativeMaterial> materials; // unique by key
    std::vector<NativeInstance> instances;
    std::vector<NativeFloor> floors;       // plan order
    // What is not a mesh: Light, Spline and Marker components exactly as the assembly has them.
    std::vector<AssemblyComponent> others;
    std::vector<AssemblyGlow> glow;
    std::vector<std::string> tags;         // "Plynth.Building", style tags
    // What each part slot of an export shows (PartSlots.h, for example "Wall_w3_Left"): the key of the material of the
    // shared slot it came from. Filled by the export's part slots step; empty in a build, whose slots are the shared ones.
    std::map<std::string, std::string> partSlots;
    std::optional<NativeLighting> lighting; // the sun and sky; empty when the scene came from a file without them

    bool operator==(const NativeScene&) const = default;
};

// The index of the mesh with that hash. Empty when there is none.
std::optional<std::size_t> findSceneMesh(const NativeScene& scene, std::string_view hash);

// Adds a mesh once by hash and gives its index. The mesh must have its hash set.
std::size_t addSceneMesh(NativeScene& scene, NativeMesh mesh);

// Triangles drawn: each instance counts its mesh's level 0 triangles.
long long sceneTriangles(const NativeScene& scene);

// The engine neutral assembly of a scene (ExportAssembly.h), with the same ids, names, groups and tags the Blender
// export gives for the same building, so the Python link and the plugin read either: one Mesh component for a mesh
// placed once, one Instanced component for a mesh placed more than once, Door and Window components for instances
// with an opening, then others. meshFile gives each mesh's file inside the export folder.
ExportAssembly nativeSceneToAssembly(const NativeScene& scene,
                                     const std::function<std::string(const NativeMesh&)>& meshFile);

}
