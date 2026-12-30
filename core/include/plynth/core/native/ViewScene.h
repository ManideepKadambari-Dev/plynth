#pragma once

#include "../Plan.h"
#include "../Status.h"
#include "NativeScene.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0 (issue 336). What the app's 3D view draws, worked out in core with no Qt, so the view stays a thin layer:
// the app turns each batch into one Qt Quick 3D model with an instance table and each mesh into one geometry.
// Everything here is for the view only; exported files keep full detail and full size textures.
//   D1  loads build/building.glb (or a scene already in memory), never a Blender FBX
//   D2  each unique mesh once, drawn by every instance of it (batches)
//   D3  groups: the shell and far version from outside; a floor's interior group loads when the camera is inside
//       that floor or the view is cut to it
//   D4  view LODs made with meshoptimizer for distant batches
//   D5  textures shown at the display size, full size when the camera is close
//   D6  a memory budget: the view warns and keeps interiors unloaded instead of overloading the PC

enum class ViewGroupKind { Shell, Far, Interior, Site }; // "shell", "far", "interior", "site"

// A view LOD: indices into the mesh's own vertices, and from what distance in metres it is used.
struct ViewLod {
    std::vector<std::uint32_t> indices;
    std::vector<NativeSubmesh> submeshes;
    double fromDistance = 0.0;

    bool operator==(const ViewLod&) const = default;
};

struct ViewMesh {
    std::size_t mesh = 0;          // index into the scene's meshes
    std::vector<ViewLod> lods;     // view only; lods[0] is always there and empty: the mesh itself; simpler ones follow
    long long bytes = 0;           // GPU memory of its buffers, every LOD included
    // The factor painted weathering puts on the base colour, one for each point; empty for a mesh with no paint.
    std::vector<Float3> shade;

    bool operator==(const ViewMesh&) const = default;
};

// Every instance of one mesh in one group with the same materials: one draw with an instance table.
struct ViewBatch {
    std::size_t mesh = 0;                           // index into ViewScene::meshes
    std::string kind;                               // plynth_kind of every instance in the batch
    Id floor;                                       // the plan floor of every instance; empty for the site
    std::vector<std::string> materials;             // material key per submesh, overrides applied
    std::vector<std::array<float, 16>> transforms;  // column major, Plynth axes; the app turns them into Y up
    std::vector<std::array<float, 4>> tints;        // per instance RGB multiplier (w is 1); empty for none; white is 1, 1, 1

    bool operator==(const ViewBatch&) const = default;
};

struct ViewGroup {
    ViewGroupKind kind = ViewGroupKind::Shell;
    Id floor;                                       // empty for the site and the far version
    std::vector<ViewBatch> batches;
    long long triangles = 0;
    long long bytes = 0;                            // meshes, instance tables and display textures of the group

    bool operator==(const ViewGroup&) const = default;
};

// One texture at the size the view shows it: a scaled copy in the view cache, made once by hash and size.
struct ViewTexture {
    std::string hash;
    std::filesystem::path full;                     // the library file
    std::filesystem::path display;                  // <cache>/<hash>_<size>.png; equals full when it is small enough
    int displaySize = 0;
    int fullSize = 0;                               // the longest side of the library file in pixels, 0 when not known

    bool operator==(const ViewTexture&) const = default;
};

struct ViewSceneOptions {
    int textureSize = 2048;                         // 1024 or 2048 on the longest side; full size up close
    long long memoryBudget = 0;                     // bytes; 0: a quarter of the free memory when the view opens
    bool viewLods = true;
    std::filesystem::path textureCache;             // build/view_textures/
    unsigned threads = 0;                           // 0: every core
};

struct ViewScene {
    std::shared_ptr<const NativeScene> scene;
    std::vector<ViewMesh> meshes;
    std::vector<ViewGroup> groups;                  // shell and site first, far, then interiors in floor order
    std::vector<ViewTexture> textures;
    long long bytes = 0;                            // everything if every group were loaded
    long long budget = 0;
    std::string warning;                            // a plain sentence when the whole building is over the budget
};

// Works out the view of a scene: groups, batches, view LODs on all cores and the display textures.
ViewScene makeViewScene(std::shared_ptr<const NativeScene> scene, const ViewSceneOptions& options,
                        std::stop_token stop = {});

struct ViewSceneLoad {
    Status status;
    ViewScene view;
};

// Reads build/building.glb (GlbReader.h) and makes its view.
ViewSceneLoad loadViewScene(const std::filesystem::path& glbFile, const ViewSceneOptions& options,
                            std::stop_token stop = {});

// Where the camera is, for choosing groups.
struct ViewCamera {
    Vec3 position;                                  // Plynth world
    std::optional<Id> cutFloor;                     // the floor the view is cut to, when cut
};

// The groups to draw now, by index: shell and site always, far when the camera is far, the interior of the floor
// the camera is inside or the view is cut to, and more interiors while the budget allows.
std::vector<std::size_t> visibleViewGroups(const ViewScene& view, const ViewCamera& camera);

// The index into ViewMesh::lods to draw at a distance in metres; 0 is the mesh itself.
std::size_t viewLodFor(const ViewMesh& mesh, double distance);

}
