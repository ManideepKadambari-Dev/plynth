#pragma once

#include "BudgetChoices.h"
#include "Status.h"

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// The game budget of a project (issue 73): how much one export may hold before the export's "budget" check warns.
// Saved in project.json "budget" (format 8, optional there: missing reads as the defaults; always written). Every
// export, both profiles, is measured against it (ExportBudgetReport.h) and it never blocks an export. The two
// texture caps are also applied when they are set: the export writes no texture with a side larger than its cap
// (ExportJob.h, textures step). An empty cap is full size, the default since 0.4.2 (issue 115): textures keep the
// size they have unless the user or a quality target (QualityTargets.h) sets a cap. Nothing here is engine specific.

inline constexpr int kDefaultMaterialBudget = 16;
// The caps every budget had before 0.4.2. The project format 9 migration turns a saved pair of exactly these into full size.
inline constexpr int kDefaultTextureSize = 2048;
inline constexpr int kDefaultSmallItemTextureSize = 1024;
inline constexpr long long kDefaultBuildingTriangles = 3000000;
inline constexpr long long kDefaultItemTriangles = 150000;
inline constexpr int kMinBudgetTextureSize = 128;
inline constexpr int kMaxBudgetTextureSize = 8192;
// An asset whose largest side is at most this many metres is a small item; its textures get the small cap.
inline constexpr double kSmallItemSize = 0.5;
// The most distance versions an export makes for one mesh (exporting/lod_rules.py).
inline constexpr int kDefaultLodCount = 3;
inline constexpr int kMaxLodCount = 7;
inline constexpr long long kMinTextureMemoryBudget = 1048576;       // 1 MiB
inline constexpr long long kMaxTextureMemoryBudget = 1099511627776; // 1 TiB
// Two faces closer than this many metres along their normal are touching for hidden face removal.
inline constexpr double kHiddenFaceGap = 0.02;

struct ExportBudget {
    int materials = kDefaultMaterialBudget;          // unique materials of building parts (furniture not counted)
    std::optional<int> textureSize;          // largest side of any exported texture, pixels, power of two; empty: full size
    std::optional<int> smallItemTextureSize; // for textures only small items use; empty: the texture size cap, if any
    long long buildingTriangles = kDefaultBuildingTriangles; // drawn in the whole export, instances per placement
    long long itemTriangles = kDefaultItemTriangles;         // one placement of one item
    // The performance limits (PerformanceReport.h), each empty (no limit) by default and saved in project.json only
    // when set, so a project without them reads and writes as before.
    std::optional<int> drawCalls;               // meshes times material slots drawn in the whole building
    std::optional<long long> textureMemory;     // bytes in an engine before compression, textures of the building
    std::optional<int> lights;                  // every light the export holds
    std::optional<int> shadowLights;            // the lights among them that cast shadows
    // The choices that keep an export light (BudgetChoices.h), each off or empty by default and saved only when set.
    PartTextureBudget partTextures;             // issue 249
    LightBudget lightBudget;                    // issue 252
    CullBudget cull;                            // issue 258
    FarProxyBudget farProxy;                    // issue 124

    bool operator==(const ExportBudget&) const = default;
};

// Checks a budget. InvalidValue with one plain sentence when materials is not 1 to 1000, a set texture size is not
// a power of two from kMinBudgetTextureSize to kMaxBudgetTextureSize, both caps are set and smallItemTextureSize
// is above textureSize, buildingTriangles is not 1000 to 1000000000, itemTriangles is not 100 to
// buildingTriangles, a set drawCalls is not 1 to 1000000, a set textureMemory is not kMinTextureMemoryBudget to
// kMaxTextureMemoryBudget bytes, a set lights or shadowLights is not 0 to 100000, shadowLights is above lights, or
// one of the choices in BudgetChoices.h is out of range (their own check functions).
Status checkExportBudget(const ExportBudget& budget);

// How the worker reshapes the objects for whatever receives them, in engine neutral words. The plain export uses
// the defaults; an engine link fills the rest for its engine (UnrealLink.h). ExportJob.h "shaping" says what each
// does.
struct ExportShaping {
    bool removeHiddenFaces = true; // faces nobody can see go, both profiles; the plain export can switch it off
    bool instances = false;        // a repeated asset is written once and placed by the instances file
    bool splitByFloor = false;     // a joined group mesh is one mesh per floor
    bool translucentApart = false; // faces with a translucent material go into their own mesh
    int maxMeshSlots = 0;          // 0: no limit; else no mesh gets more material slots than this
    bool packOrm = false;          // occlusion, roughness and metallic maps of a material in one image
    // From the project's quality target (QualityTargets.h); the defaults are the "full" target's and change nothing.
    bool nanite = true;               // the engine draws opaque meshes with its own detail system
    int lodCount = kDefaultLodCount;  // the most distance versions a mesh the engine does not draw that way gets
    std::string collision = "simple"; // "simple": collision meshes answer traces too; "detailed": traces hit the mesh
    std::vector<std::string> extras;  // further switches of the target, for the engine to read
    // Issue 169. Every part (everything but walls, floors, slabs, ceilings and roofs) leaves the shell's group
    // files. A library asset placement (item, opening asset, stair, railing or part asset) goes into the
    // parts file as a slot with its library asset and variant; the Plynth-made parts go into one parts file per
    // group, <Stem>[_<Group>]_Parts.fbx. The Unreal link sets it; plain never does. Job shaping "parts_apart" and
    // "parts_file", written only when on.
    bool partsApart = false;
    // Issue 168. Library materials whose files are not copied into the building export (their cached export has
    // them). Job shaping "library_materials", written only when not empty.
    std::vector<std::string> libraryMaterials;
    // Issue 182. The lossless cuts (equal slots merged, one colour and grey pictures made smaller, opaque alpha
    // dropped, equal files written once, duplicate faces and unread layers removed) and repeated placements sharing
    // one mesh. Both on for every export; off only for the comparison tests, there is no user option. Job shaping
    // "lighten" and "share_repeats", each written only when false.
    bool lighten = true;
    bool shareRepeats = true;
    // Issues 121, 122 and 161. User choices, off in the full quality target, switched on by the CLI flags --atlas,
    // --trim-sheets and --bake-wear or by a quality target whose extras name "atlas", "trim_sheet" or "bake_wear".
    // atlas: the pictures of small fittings and props go on shared pages. trimSheet: the pictures of skirtings, sills,
    // casings, cornices, railings and guards go on shared sheets. Both keep every pixel of every picture. bakeWear: a
    // vertex colour layer Plynth_Shape holds occlusion, edge and thickness. Job shaping "atlas", "trim_sheet" and
    // "bake_wear", each written only when on.
    bool atlas = false;
    bool trimSheet = false;
    bool bakeWear = false;
    // Issue 123. Every face of the building is told inside (it looks into a room) or outside, every mesh with both
    // kinds is cut in two, and an engine profile joins the two apart (SM_<Stem>_<floor> and SM_<Stem>_<floor>_Inside), so
    // an engine can hide the rooms while the player is outside. Job shaping "split_interior", written only when true.
    bool splitInterior = false;
    // Issue 256. Also write <Stem>_Exterior, one mesh made of the outside faces of everything, with every opening in an
    // outside wall closed by a back plane, for buildings that are never entered. Job shaping "exterior_only", written
    // only when true. Never changes the building's own files.
    bool exteriorOnly = false;
    // 0.7.0. Nothing but what can be seen from outside is exported: no furniture, no inside walls, floors, lights or
    // parts, and a back plane behind every door and window. It turns fakeInteriors on and splitInterior, exteriorOnly and
    // the modular kit off.
    bool shellOnly = false;
    // Issue 257. A user choice, off by default: one point pictures of the building's largest rooms (or the pictures of
    // fakeInteriorsFolder when not empty) in one atlas, T_<Stem>_Interiors.png, with <Stem>_interiors.json, for
    // windows that show fake rooms. Job shaping "fake_interiors": {"source": "rooms" or "folder", "folder", "cell"},
    // written only when on.
    bool fakeInteriors = false;
    std::string fakeInteriorsFolder;
    int fakeInteriorsCell = 1024;
    // The export tells the mean colour of the rooms ("room_colour"), which closed window glass shows from far away. Not
    // needed with fakeInteriors, whose pictures give it.
    bool roomColour = false;
    // Issue 275 (0.5.5). The translucent faces of the shell of every floor go into one glass mesh for the whole
    // building, named as the floor meshes are with "Glass" in place of the floor id (shape_rules.floor_mesh_name), instead
    // of one per floor; with splitInterior the glass that looks into rooms goes into its _Inside twin. Since 0.6.0 the glass of
    // every part that never moves (Plynth-made or a library asset) and of every kit piece the building places joins it
    // too, so every other mesh is opaque and Nanite. The panes of the door leaves and window sashes that swing are copied
    // in, marked in the glass mesh's second UV map, and each such leaf gets a still copy without its glass beside it in
    // the openings file; the leaf keeps its glass for the real door near the player. No face changes. The Unreal link sets it; plain never does. Job shaping "glass_together", written only when true.
    bool glassTogether = false;
    // Issue 271 (0.5.5). The opaque shell of each floor is cut by surface into walls, floors and ceilings (slabs go with
    // floors, roofs with ceilings of the top floor): the floor mesh's name with _Walls, _Floors or _Ceilings after the
    // floor id and before _Inside and the part number (shape_rules.floor_mesh_name), so the engine's lighting sees each surface as its own mesh. No face
    // changes. The Unreal link sets it; plain never does. Job shaping "surfaces_apart", written only when true.
    bool surfacesApart = false;
    // 0.6.0. The small parts that never move (trims, frames, bands, rails, posts and the like) are joined into one mesh
    // for each floor, at most four materials each so every material keeps its own colour lane, so a change to one part
    // imports its floor's meshes again and no other (native/steps/JoinMeshes.h). With a kit that replaces the walls, every wall, corner, opening, floor and
    // ceiling piece it places joins the shell's walls, floors and ceilings meshes of its floor. Library assets, props,
    // stairs, gates, glowing parts and lights keep components of their own. The Unreal link sets it; plain never
    // does. Job shaping "merge_parts", written only when true.
    bool mergeParts = false;
    // 0.7.0. The inside of a tall building is set apart as with splitInterior and told apart by floor: everything inside
    // that stays on one floor is tagged "Plynth.Floor:<floor>" (native/steps/InteriorFloors.h), no mesh joins two floors
    // and the glass is cut by floor. Nothing changes for a building with fewer than kInteriorFloorsLeast floors. The
    // Unreal link sets it when the user asks for it; plain never does.
    bool interiorFloors = false;

    bool operator==(const ExportShaping&) const = default;
};

// The fewest floors of a building whose inside is sent floor by floor. Below it one Blueprint holds the whole inside.
inline constexpr std::size_t kInteriorFloorsLeast = 4;

// Says whether an export with these choices tells the inside of a building with that many floors apart by floor.
inline bool setsFloorsApart(const ExportShaping& shaping, std::size_t floors)
{
    return shaping.interiorFloors && floors >= kInteriorFloorsLeast;
}

// Issue 182. What an export costs an engine. The worker counts "after" on what it wrote and "before" as it would
// have been without the lossless cuts, so the report shows both; core adds fileBytes over the moved files. The
// JSON form is in ExportBudgetReport.h (exportWeightToJson).
struct ExportWeightCounts {
    int meshes = 0;                // mesh data written (a shared mesh once)
    int objects = 0;               // placed objects
    long long storedTriangles = 0; // triangles written into files (a shared mesh once)
    int materialSlots = 0;         // material slots over every placed object, the draw calls
    int textures = 0;              // unique pictures, embedded ones included
    long long textureBytes = 0;    // on disk
    long long textureMemory = 0;   // in an engine before compression: pixels times channels, a third more for mips

    bool operator==(const ExportWeightCounts&) const = default;
};

struct ExportWeightCuts {
    int sharedMeshes = 0;        // repeated placements written once
    int mergedSlots = 0;         // slots joined because their materials are equal
    int constantTextures = 0;    // one colour pictures made a value or a 4 by 4 picture
    int greyTextures = 0;        // written with one channel
    int opaqueAlphaDropped = 0;
    int duplicateTextures = 0;   // equal content written once
    long long duplicateFaces = 0;
    int unusedUvLayers = 0;
    int unusedColourLayers = 0;
    int packedOrm = 0;

    bool operator==(const ExportWeightCuts&) const = default;
};

struct ExportWeight {
    ExportWeightCounts before;
    ExportWeightCounts after;
    ExportWeightCuts cuts;
    long long fileBytes = 0;     // every file of the export, textures included

    bool operator==(const ExportWeight&) const = default;
};

// What the worker measured, read from its result (ExportJob.h, exportOutput). Every field is optional in the
// result; missing reads as empty or zero.

// One mesh in a written file.
struct ExportMeshOutput {
    std::string name;           // the mesh as named in the file
    int slotCount = 0;          // material slots on it
    long long triangles = 0;
    bool translucent = false;   // at least one slot shows a translucent material
    // Performance report (PerformanceReport.h), all missing in a result from before it. floor is the plan floor the
    // mesh is on; empty for a mesh built outside any floor or one that joins several floors, which then lists the
    // triangles each floor gave it in floorTriangles. materials are the names of its material slots, each once.
    std::string floor;
    std::map<std::string, long long> floorTriangles;
    std::vector<std::string> materials;
    // Unreal 2.0 (issue 241): SHA-1 of the positions, normals, UVs, indices and slot names, with the maker version
    // mixed in, as 40 lower case hex digits. Empty when the worker did not report one; the link then treats the
    // mesh as changed.
    std::string hash;
    // Unreal 2.0 (issue 240): the material slot names of the mesh in slot order, and the simple collision it carries:
    // "ucx" (collision meshes in the file), "box", "convex" or "none". Empty when the worker did not report them; the
    // assembly then lists no slots and takes "ucx" for a mesh the file gives collision meshes and "none" otherwise.
    std::vector<std::string> slotNames;
    std::string collision;
    // Issue 123: "inside" or "outside" on a mesh of a building whose inside was set apart (ExportShaping::splitInterior);
    // empty on every other mesh.
    std::string zone;

    bool operator==(const ExportMeshOutput&) const = default;
};

// One texture file the export wrote into Textures/.
struct ExportTextureOutput {
    std::string file;           // the file name inside Textures/
    int width = 0;
    int height = 0;
    int sourceWidth = 0;        // the size of the image it came from; equal to width and height when not resized
    int sourceHeight = 0;
    long long bytes = 0;
    std::vector<std::string> packed; // for a packed image the channels in R, G, B order:
                                     // {"occlusion", "roughness", "metallic"}; empty otherwise
    long long packedSourcePixels = 0; // for a packed image the pixels of the separate maps it holds; 0 otherwise
    bool constant = false;            // issue 182: one colour written as a 4 by 4 picture, not made smaller by a cap
    bool value = false;               // a constant picture the file carries as a material value (GLB), not as a picture
    long long memory = 0;             // what it takes in an engine before compression, pixels times channels and mips; 0 when the result has none
    std::string partKind;             // issue 249: the kind of part a part texture cap applied to ("item", "door", ...); empty when none did
    std::string hash;                 // what the picture holds, 16 hex digits (40, a SHA-1, in reports before 0.7.0); empty when not worked out
    // Issue 241, incremental export: SHA-1 of everything the picture is made from (the material entry, the source
    // images' bytes, the size cap, the bake settings and the worker's maker version), "source_hash"; empty when not
    // worked out. reused: the worker copied the last export's file instead of making it again ("reused", only when true).
    std::string sourceHash;
    bool reused = false;

    bool operator==(const ExportTextureOutput&) const = default;
};

// One item of the export: every placement of one asset, or one generator item.
struct ExportItemOutput {
    std::string name;           // the asset id, or the generator item's object name
    std::string kind;           // "asset" or "generator"
    int placed = 0;             // placements in the export
    bool instanced = false;     // written once and placed by the instances file
    bool smallItem = false;     // largest side at most kSmallItemSize
    long long triangles = 0;    // of one placement

    bool operator==(const ExportItemOutput&) const = default;
};

// One light the export holds (the performance report counts them).
struct ExportLightOutput {
    std::string name;
    std::string floor;          // the plan floor it was built on; empty when it has none
    std::string kind;           // "point", "strip" or "spot"
    bool shadow = true;         // it casts shadows

    bool operator==(const ExportLightOutput&) const = default;
};

// One placement of an instanced mesh. matrix is the 4 by 4 transform, row by row, in the building's frame (metres,
// Z up, as building.blend), always with a positive determinant: a mirrored placement uses the mirrored mesh.
struct ExportPlacement {
    std::string id;             // the plan id of the item, opening or railing
    std::string group;          // the export group the placement belongs to
    std::array<double, 16> matrix{};
    std::string floor;          // the plan floor it was built on; empty when the result has none

    bool operator==(const ExportPlacement&) const = default;
};

// One mesh of the instances file and where it goes.
struct ExportInstanceMesh {
    ExportMeshOutput mesh;
    std::string asset;          // the asset id
    std::string kind;           // the placed object's plynth_kind: "item", "door", "window", "railing"
    bool mirrored = false;      // the asset mirrored on its own X axis, for mirrored placements
    double cullDistance = 0.0;  // issue 258: metres beyond which the engine stops drawing it; 0 when the budget gives none
    std::vector<ExportPlacement> placements;

    bool operator==(const ExportInstanceMesh&) const = default;
};

// Issue 124: the far version of the building the worker wrote: one merged mesh and one baked picture, next to the
// full building. The picture is in Textures/.
struct ExportFarOutput {
    std::string file;           // the file that holds the far mesh; for an engine link the link bundle, <Stem>_link.json
    std::string texture;        // the picture's file name inside Textures/, "<Stem>_Far_BaseColor.png"
    int textureSize = 0;        // its side in pixels
    long long triangles = 0;    // of the far mesh
    long long sourceTriangles = 0; // of the shell it was made from
    double distance = 0.0;      // metres from where the engine swaps to it

    bool operator==(const ExportFarOutput&) const = default;
};

struct ExportInstancesOutput {
    std::string file;           // the instances FBX inside the staging folder
    long long objects = 0;      // meshes and their collision
    long long triangles = 0;    // each mesh once
    std::vector<ExportInstanceMesh> meshes;

    bool operator==(const ExportInstancesOutput&) const = default;
};

// The name of the instances FBX and of the placements file an export writes when shaping.instances is on.
inline constexpr std::string_view kFarFileSuffix = "_Far.fbx";
inline constexpr std::string_view kFarTextureSuffix = "_Far_BaseColor.png";
inline constexpr std::string_view kInstancesFileSuffix = "_Instances.fbx";
inline constexpr std::string_view kInstancesDataSuffix = "_instances.json";
// Issue 169: the parts file (placements, export-instances form) and the Plynth-made parts' mesh file of a group.
inline constexpr std::string_view kPartsDataSuffix = "_parts.json";
inline constexpr std::string_view kPartsFileSuffix = "_Parts.fbx";
inline constexpr std::string_view kExportInstancesFormat = "plynth-export-instances";
inline constexpr int kExportInstancesVersion = 1;

}
