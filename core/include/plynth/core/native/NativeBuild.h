#pragma once

#include "../Blender.h"
#include "../Build.h"
#include "../BuildJob.h"
#include "../BuildParts.h"
#include "../BuildProblem.h"
#include "../Collision.h"
#include "../Library.h"
#include "../Project.h"
#include "../Status.h"
#include "NativeMesh.h"
#include "NativeScene.h"
#include "NativeShaping.h"

#include <filesystem>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0 (issues 331 and 333). The native build engine: the same BuildPlan core already works out for Blender
// (makeBuildPlan) turned into meshes in memory, on all cores, with no Blender. It is a pipeline of ordered steps,
// each a registry entry in its own file in core/src/native/steps/ with a NativeStepRegistrar, the same way the
// Blender worker has its steps; adding a step never edits existing code. Each step's time is reported as
// {"step", "ms"} (BuildStepTime), under the same step names the Blender worker uses where the job is the same
// ("walls", "openings", "rooms", "slabs", "stairs", "roofs", "parts", "items", "collision", "uvs").
//
// Step order numbers (gaps left for later steps):
//   Build phase:  walls 100, slabs 110, rooms 120, stairs 130, roofs 140, parts 150, opening_assets 155 (catalog doors
//                 and windows), fills 160, openings 200
//                 (all cutters of a building in one Manifold tree), items 300, uvs 400, decals 405, bevel 410, normals 420,
//                 collision 500, weathering 880 (the look's dirt and wear, painted once nothing else changes the
//                 meshes), assemble 900
//   Export phase: fake_interiors 12 (room pictures of the building as it was built), hidden_faces 20 (faces nobody can
//                 see go), shell_only 45 (only the outside stays, when asked for), texture_limits 60,
//                 lightmap_uvs 95 (xatlas), lods 100 (meshoptimizer, export only),
//                 cull_distance 110, far_proxy 200, kit 250, part_slots 251 (a material slot
//                 for each wall face and part), interior_floors 253 (the inside of a tall building told apart by floor,
//                 links), joining and one glass mesh 252 to 260 (links),
//                 lightmap_uvs_late 290 (the meshes made since), clean_paint 280 (links), textures 300,
//                 write_glb 800, link_bundle 850, checks 900
// A step adds work objects, changes them, or (assemble) turns them into the scene's unique meshes and instances.

inline constexpr std::string_view kBuildGlbFileName = "building.glb"; // in build/, read by the export and the 3D view
inline constexpr std::string_view kBuildMeshFolderName = "meshes"; // beside it, the library meshes building.glb names

enum class NativePhase { Build, Export };

// One built object before the assemble step: world coordinates, one per object the Blender build would make.
struct NativeWorkObject {
    std::string object;           // the Blender object name, for example "f1_w3_Wall"
    std::string kind;             // plynth_kind
    Id id;                        // plynth_id
    Id floor;                     // empty for the site
    std::string group;            // the send group, as NativeInstance::group
    bool interior = false;
    int index = -1;               // a roof section's index (plynth_roof_index); -1 for every other object
    NativeMesh mesh;              // world coordinates
    bool bevel = true;            // BuildPart::bevel
    std::optional<double> bevelWidth;
    PartUv uv = PartUv::World;
    std::vector<CollisionPiece> collision;
    std::vector<std::vector<Vec3>> hulls;
    // A door leaf or window sash that swings: the world point it turns on (the bottom of the hinge side) and how far it
    // opens in degrees, positive when the free edge turns counter clockwise seen from above. Empty for everything else.
    std::optional<Vec3> hinge;
    double openAngle = 0.0;
};

// What the steps are given.
struct NativeBuildInput {
    const Project* project = nullptr;          // the resolved project
    const BuildPlan* plan = nullptr;           // makeBuildPlan of it, with the library's catalogs
    BuildSettings settings;
    std::filesystem::path projectFolder;       // relative picture names (a jali's image) are read from here
    std::optional<LibraryPaths> library;       // empty: no library items
    std::optional<BlenderInstall> blender;     // only for converting a .blend asset that has no asset.glb yet; empty: none
    unsigned threads = 0;                      // 0: every core
    // Told before each Build phase step starts: its id, its place from 1 and how many there are. Optional.
    std::function<void(std::string_view step, int index, int count)> onStep;
    // Told while library assets are converted before a step reads them: how many are done, of how many. Optional. One call
    // at a time, but from any thread.
    std::function<void(int done, int total)> onAssetsConverted;
};

// What a step works on. Steps run one after another; a step may use every core inside itself.
struct NativeBuildContext {
    const NativeBuildInput* input = nullptr;
    std::vector<NativeWorkObject> objects;     // made by the build steps, emptied by assemble
    NativeScene scene;                         // filled by items (library meshes) and assemble
    std::vector<BuildProblem> problems;        // worker problems, with step set to the step's id
    BuildCounts counts;
    std::set<Id> failedOpeningAssets;          // openings whose catalog asset could not be read; fills builds its own there
    std::stop_token stop;
    NativeExportShaping shaping;               // the export's LOD and far version choices; the Build phase ignores it
};

class NativeStep {
public:
    virtual ~NativeStep() = default;

    // Stable lower case id, the step name in the report, for example "openings".
    virtual std::string_view id() const = 0;
    virtual NativePhase phase() const = 0;
    // Order inside its phase, lower first; ties by id.
    virtual int order() const = 0;
    // Does the step. Ok, or the error that stops the build (Cancelled when stop was asked for). Problems that do
    // not stop the build go into context.problems.
    virtual Status run(NativeBuildContext& context) const = 0;
};

// Adds a step. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerNativeStep(std::unique_ptr<NativeStep> step);

// Registers a step while the program starts.
struct NativeStepRegistrar {
    explicit NativeStepRegistrar(std::unique_ptr<NativeStep> step);
};

// The steps of a phase, in order.
std::vector<const NativeStep*> nativeSteps(NativePhase phase);

// What buildNativeScene gives.
struct NativeBuildOutcome {
    Status status;
    NativeScene scene;
    std::vector<BuildStepTime> steps;
    std::vector<BuildProblem> problems;
    BuildCounts counts;
    long long objects = 0;     // work objects before assemble
    long long triangles = 0;   // sceneTriangles
    long long peakBytes = 0;   // the most memory the build held, for the measurements of issue 331
};

// Runs every Build phase step in order, timing each. Blocks; nothing is written to disk. The parity harness and
// the tests call it directly.
NativeBuildOutcome buildNativeScene(const NativeBuildInput& input, std::stop_token stop = {});

}
