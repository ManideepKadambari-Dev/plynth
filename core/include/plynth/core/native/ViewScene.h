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
//   D5  textures shown at the display size, full size when the camera is close, nearest first while they fit
//   D6  memory budgets for the graphics card and for the PC: the view warns and keeps interiors unloaded instead of
//       overloading either

enum class ViewGroupKind { Shell, Far, Interior, Site }; // "shell", "far", "interior", "site"

// A view LOD: indices into the mesh's own vertices, and from what distance in metres it is used.
struct ViewLod {
    std::vector<std::uint32_t> indices;
    std::vector<NativeSubmesh> submeshes;
    double fromDistance = 0.0;

    bool operator==(const ViewLod&) const = default;
};

// A box around a few neighbouring triangles of one submesh, in the mesh's own frame. The view measures how close the camera
// is to each material with these, since one mesh can hold the walls of a whole floor.
struct ViewPatch {
    Float3 low;
    Float3 high;
    std::uint32_t submesh = 0;

    bool operator==(const ViewPatch&) const = default;
};

struct ViewMesh {
    std::size_t mesh = 0;          // index into the scene's meshes
    std::vector<ViewLod> lods;     // view only; lods[0] is always there and empty: the mesh itself; simpler ones follow
    std::vector<ViewPatch> patches;
    long long bytes = 0;           // its buffers at full detail: on the graphics card, and once more in RAM while it is loaded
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
    std::vector<std::uint32_t> instances;           // per transform, its index in the scene's instances, which hold the object names

    bool operator==(const ViewBatch&) const = default;
};

struct ViewGroup {
    ViewGroupKind kind = ViewGroupKind::Shell;
    Id floor;                                       // empty for the site and the far version
    std::vector<ViewBatch> batches;
    long long triangles = 0;
    long long bytes = 0;                            // graphics memory: meshes, instance tables and display textures of the group
    long long ramBytes = 0;                         // the copies of its meshes and instance tables kept in RAM while it is loaded

    bool operator==(const ViewGroup&) const = default;
};

// One texture at the size the view shows it: a scaled copy in the view cache, made once by hash and size.
struct ViewTexture {
    std::string hash;
    std::filesystem::path full;                     // the library file
    std::filesystem::path display;                  // <cache>/<hash>_<size>.png; equals full when it is small enough
    int displaySize = 0;
    int fullSize = 0;                               // the longest side of the library file in pixels, 0 when not known
    long long displayBytes = 0;                     // graphics memory of the display copy, with its smaller levels
    long long fullBytes = 0;                        // the same for the library file

    bool operator==(const ViewTexture&) const = default;
};

struct ViewSceneOptions {
    int textureSize = 2048;                         // 1024 or 2048 on the longest side; full size up close
    long long memoryBudget = 0;                     // graphics memory the view may use in bytes; 0: worked out
    long long graphicsMemory = 0;                   // what the graphics card can give the program in bytes; 0: not known
    long long ramBudget = 0;                        // RAM the view may use in bytes; 0: a quarter of the free memory, at most 4 GB
    bool viewLods = true;
    std::filesystem::path textureCache;             // build/view_textures/
    unsigned threads = 0;                           // 0: every core
};

struct ViewScene {
    std::shared_ptr<const NativeScene> scene;
    std::vector<ViewMesh> meshes;
    std::vector<ViewGroup> groups;                  // shell and site first, far, then interiors in floor order
    std::vector<ViewTexture> textures;
    std::vector<std::vector<std::size_t>> materialTextures; // per scene material, its maps as indices into textures
    long long bytes = 0;                            // graphics memory if every group were loaded, maps at the display size
    long long budget = 0;                           // graphics memory for everything, full size maps included
    long long groupBudget = 0;                      // the part of budget groups may fill; the rest is kept for full size maps
    long long ramBase = 0;                          // RAM of the scene, the view levels and the placements, loaded or not
    long long ramBytes = 0;                         // RAM if every group were loaded
    long long ramBudget = 0;
    std::string warning;                            // a plain sentence when the whole building is over a budget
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
    std::vector<std::size_t> needed;                // groups to draw whatever the budget, for showing single objects
};

// The groups to draw now, by index: shell and site always, far when the camera is far, the interior of the floor
// the camera is inside or the view is cut to, the needed ones, and more interiors while both budgets allow.
std::vector<std::size_t> visibleViewGroups(const ViewScene& view, const ViewCamera& camera);

// The index into ViewMesh::lods to draw at a distance in metres; 0 is the mesh itself.
std::size_t viewLodFor(const ViewMesh& mesh, double distance);

// The graphics memory these groups take together, each mesh and display texture counted once.
long long viewGroupBytes(const ViewScene& view, const std::vector<std::size_t>& groups);

// The placements that carry one of these object names. An item made of several parts has its own name in front of
// each part's name, and every part counts.
struct ViewShowOnly {
    std::vector<char> instances;                    // per scene instance, 1 when it is one of the named objects
    std::vector<std::size_t> groups;                // the groups that hold them, in order
    std::size_t matched = 0;                        // how many placements carry one of the names
};
ViewShowOnly viewObjectsNamed(const ViewScene& view, const std::vector<std::string>& names);

// How far each submesh of a batch is from a point in metres, over the batch's placements, infinity when it is not within
// reach. only, when given, says per scene instance whether it counts.
std::vector<double> viewBatchDistances(const ViewScene& view, const ViewBatch& batch, const Vec3& point, double reach,
                                       const std::vector<char>* only = nullptr);

// A material close to the camera.
struct ViewNearMaterial {
    std::size_t material = 0;                       // index into the scene's materials
    double distance = 0.0;                          // metres
};

// The textures to show at full size, by index, nearest material first while they fit beside used, the graphics memory of
// the loaded groups. The farthest are left out first. now lists the ones at full size already: they give way only to a
// material that is clearly nearer, so the maps do not swap back and forth.
std::vector<std::size_t> fullViewTextures(const ViewScene& view, const std::vector<ViewNearMaterial>& nearby, long long used,
                                          const std::vector<std::size_t>& now = {});

}
