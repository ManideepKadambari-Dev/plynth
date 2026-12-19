#pragma once

#include "BlenderJob.h"
#include "BuildFinish.h"
#include "BuildGeometry.h"
#include "BuildParts.h"
#include "BuildProblem.h"
#include "Choices.h"
#include "Collision.h"
#include "GeneratorBuild.h"
#include "MaterialSlots.h"
#include "Materials.h"
#include "Plan.h"
#include "Project.h"
#include "RailingAssets.h"
#include "Ruins.h"
#include "Status.h"
#include "catalog/MaterialInfo.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The build plan: everything a build makes of a project, worked out by makeBuildPlan from the plan, the shapes of
// BuildGeometry.h, the asset files the items use and the build settings, and the problems found on the way. The
// native build (native/NativeBuild.h) turns it into meshes.
//
// Surfaces and UVs:
// - a built face's material is named after its slot (MaterialSlots.h); slots that show the same catalog material
//   use the same image files; furniture keeps the materials of its asset
// - UVs are in metres divided by the material's tile size (neutral surfaces: 1 m): wall side faces u along
//   their ring from its first point and v up from the floor's level; wall tops, floors and thresholds world
//   (X, Y); ceilings (X, -Y); the faces a cut makes, fills and anything else are projected on the world plane
//   their normal is closest to

inline constexpr std::string_view kBuildFolderName = "build";
inline constexpr std::string_view kBuildMaterialsFileName = "materials.json";
inline constexpr std::string_view kBuildTexturesFolder = "textures";
inline constexpr std::string_view kBuildPreviewTexturesFolder = "preview_textures";

// The finished-look settings of DESIGN.md section 7.13a that are fixed for now.
inline constexpr double kBuildBevelWidth = 0.01; // metres; 0 turns the bevel off
inline constexpr int kBuildBevelSegments = 2;

struct BuildSettings {
    double bevelWidth = kBuildBevelWidth;
    int bevelSegments = kBuildBevelSegments;
    bool fillOpenings = true; // put a door or window in every door and window opening

    bool operator==(const BuildSettings&) const = default;
};

// Problem codes found by core before Blender starts (step "check"):
//   opening_does_not_fit (error, the opening is not cut; the message is checkOpeningFit's),
//   room_not_closed (error, no floor or ceiling), missing_asset (error, the item is left out),
//   asset_broken (error, the asset is Broken or its asset.blend is gone; the item is left out),
//   missing_asset and asset_broken also for an opening's catalog door or window (error; object the opening; it
//   gets the fill Plynth builds), stretched_frame (warning, a named door or window needs more than
//   kMaxOpeningAssetStretch), opening_fit_ignored (warning, the fit is not stretch but the opening gets no
//   catalog asset, so the fit does nothing; object the opening), trim_profile_missing (warning, the square profile was used; object the floor),
//   no_library (error, no library is set or it cannot open; every item is left out, object empty),
//   and every other itemProblemName (warnings: no_room, outside_room, overlaps_item, overlaps_wall,
//   overlaps_opening, off_wall, too_tall, size_changed),
//   missing_material (warning, the surface gets its neutral look), material_broken (warning, the same),
//   below_ground_no_walls (warning, a floor below the ground floor has no walls; object empty),
//   wall_top_too_thin (warning, the wall's batter was reduced to keep its top 0.05 m thick; object the wall),
//   opening_outside_sloped_wall (warning, an asset's depth reaches past the face of a battered wall; object the
//   opening),
//   opening_below_ground (warning, an opening whose wall has the earth against its outside face; object the
//   opening), stair_down_no_floor (error, a stair marked down has no floor below it), light_well_not_below_ground
//   (warning) and light_well_outline_invalid (error), both from the light well part maker (BelowGround.h).
//   fill_unknown and corner_glass_mismatch (warnings, Facade.h; right after the floor's opening problems),
//   cladding_outside_wall (warning, from the cladding part maker, Facade.h; object the zone).
//   One material problem per material id and object that names it: object is the wall, room or opening
//   (ResolvedMaterial::from), or empty for a project default. no_library is also reported when the plan uses a
//   material and there is no library.
// Codes the worker steps report: cut_failed (error), fill_failed (warning, the opening is cut but empty),
// asset_load_failed (error), bevel_failed (warning, the walls are left sharp), material_failed (warning, a
// map could not be loaded and the surface got its neutral look), collision_failed (warning, a collision piece
// or a hull could not be made; object is the room, floor, stair or item), weighted_normals_failed (warning, the
// look's weighted normals could not be set on an object, which keeps its normals). New steps may add codes.
// Also found by core: the StairProblem codes of Stairs.h (object the stair), the RoofProblem codes
// of Roofs.h (object the roof section entry, or empty), and outline_failed (error: an outline of the floor could
// not be worked out by the rules of Storeys.h, so its slab or roof would be wrong; object empty). Found by the
// worker: slab_failed, stair_failed and roof_failed (errors: the mesh could not be made and is left out, so the
// export's build_complete check fails; floor is always set; object is a plan id, never an object name: the
// floor for a slab, the stair for a stair, and for a roof its section entry, or the floor when the section
// follows the plan's default), roof_face_skipped (warning: one face of a roof section could not be made and is left
// out, the rest of the section is built; same object as roof_failed),
// preview_failed (warning: a preview part could not be written; the 3D view then loads building.fbx).
// Build parts (BuildParts.h): found by core part_invalid (error, see makeBuildPlan); found by the worker
// part_failed (error: the part's mesh could not be made and is left out; object the part's plynth_id) and
// part_piece_skipped (warning: a prism, face or sweep of a part could not be made and is left out, the rest of the
// part is built; same object). The
// makers' own codes are in their headers, for example canopy_outline_invalid, canopy_type_fallback,
// canopy_unsupported and floor_overhang (Canopies.h).
// Stair assets: each asset stair's asset joins "assets" like an item's (BuildAssetState with its materialNames and
// parts). Found by core: missing_asset and asset_broken (errors, object the stair: the stair is built by its type
// instead, and its hole, guard and side railings follow that type), then stairAssetProblems
// (catalog/StairAssetInfo.h), then the stair's own problems. A look material that is missing or broken gets
// missing_material or material_broken with the stair as object, and its slot keeps the asset's material.
// Railing assets (RailingAssets.h): missing_asset and asset_broken (errors, object the railing, the style's own
// posts or infill are built) and asset_unmeasured (warning, the same).
// Part assets (PartAssets.h, fitPartAsset): missing_asset and asset_broken (errors, object the part, Plynth's own
// piece is built), asset_unmeasured, part_asset_cannot_fit and part_asset_stretched (warnings, the same). A look
// material that is missing or broken gets missing_material or material_broken with the part as object. A placement
// with a taken object name or a bad scale gets part_invalid and is left out.
// Light strips (LightStrips.h): light_strip_stair_missing (error, object the strip), light_strip_stair_asset
// (warning, the same).
// False ceilings (FalseCeilings.h): false_ceiling_room_open (warning, the false ceiling is left out) and
// false_ceiling_style_unknown (warning, it is built flat), object the room. Ceiling fixtures (CeilingFixtures.h):
// fixture_kind_unknown and fixture_room_missing (warnings, the set is left out) and fixture_places_capped (warning,
// only the first kMaxFixturePlaces are built), object the set.
// Generator items (GeneratorBuild.h): found by core missing_generator, generator_broken (errors),
// generator_changed (warnings); found by the worker generator_failed (error) and generator_size (warning).
// object is the item. A generator's material that is missing or broken gives missing_material or material_broken
// with object the item.

// The maps of one material inside an asset, absolute paths (AssetInfo.h). opacity and occlusion are empty
// when it has none. Full size; the build makes its own preview copies.
struct BuildAssetMaterial {
    std::string name; // the material's name in asset.blend
    std::filesystem::path baseColor;
    std::filesystem::path normal;
    std::filesystem::path roughness;
    std::filesystem::path metallic;
    std::filesystem::path opacity;
    std::filesystem::path occlusion;
    // Issue 167: the extra channels only (MaterialMaps.h), absolute paths; empty when it has none. Job "maps" gains
    // the channel names as optional keys, and the entry gains "surface" (only the keys whose map is there).
    std::map<MapChannel, std::filesystem::path> extraMaps;
    MaterialSurface surface; // used only with extraMaps
    // The UV map the maps are laid out in, for an asset cleaned before its maps were moved into the first UV map
    // (AssetInfo.h uvMap); empty: the first UV map. Written to the job as "uv_map" only when set. The build moves it
    // into the first UV map on the faces of this material.
    std::string uvMap;
    // What the asset's model file said about the material's sides and alpha (AssetInfo.h source). Written to the
    // job as "two_sided", "alpha_mode" and "alpha_cutoff", each only when set.
    SourceSurface source;

    bool operator==(const BuildAssetMaterial&) const = default;
};

// What the build needs to know about one asset from the library.
struct BuildAssetState {
    std::filesystem::path blendFile; // items/<id>/asset.blend
    bool broken = false;             // AssetState::Broken, or asset.blend is not there
    std::string problem;             // why, when broken
    std::vector<BuildAssetMaterial> materials; // AssetInfo::materialMaps; empty before the asset is refreshed
    std::optional<ItemSize> size;    // the measured size, for fitting it into an opening; empty when unknown
    std::vector<std::string> materialNames;           // AssetInfo::materials
    std::optional<std::vector<AssetPart>> parts;       // AssetInfo::parts; empty when unknown
    std::vector<AssetLight> lights;                    // AssetInfo::lights
    std::vector<AssetGlowLook> glows;                  // assetGlowLooks of the asset: the materials that glow
};

// Says what the library has for an asset id. Empty when the asset is not in the library.
using BuildAssetSource = std::function<std::optional<BuildAssetState>(std::string_view assetId)>;

// An asset file the job lists. Its objects are in the collection named after the id (AssetInfo.h).
struct BuildAsset {
    std::string id;
    std::filesystem::path blendFile;
    std::vector<BuildAssetMaterial> materials;
    // The glowing materials of a lamp asset (assetGlowLooks): the worker makes each glow with its colour and strength.
    std::vector<AssetGlowLook> glows;

    bool operator==(const BuildAsset&) const = default;
};

// A library material the job lists, with its map files. opacity and occlusion are empty when it has none.
struct BuildMaterial {
    std::string id;
    TileSize tileSize;
    // The material's texture placement (MaterialInfo), empty when it has none. Job "uv_offset" and "uv_rotation",
    // written only when set.
    std::optional<std::array<double, 2>> uvOffset;
    std::optional<double> uvRotation;
    std::filesystem::path baseColor;
    std::filesystem::path normal;
    std::filesystem::path roughness;
    std::filesystem::path metallic;
    std::filesystem::path opacity;
    std::filesystem::path occlusion;
    std::map<MapChannel, std::filesystem::path> extraMaps; // issue 167, as in BuildAssetMaterial
    MaterialSurface surface;                               // used only with extraMaps

    bool operator==(const BuildMaterial&) const = default;
};

// What the build needs to know about one material from the library.
struct BuildMaterialState {
    BuildMaterial material;
    bool broken = false; // MaterialState::Broken, info.json unreadable, or a map file is not there
    std::string problem; // why, when broken
};

// Says what the library has for a material id. Empty when the material is not in the library.
using BuildMaterialSource = std::function<std::optional<BuildMaterialState>(std::string_view materialId)>;

// One material slot of the build (MaterialSlots.h).
struct BuildSlot {
    std::string name;     // for example "Living_Floor"
    std::string material; // the catalog id it shows; empty for the neutral look
    std::string surface;  // the neutral surface whose look it gets when material is empty, for example "Floor"

    bool operator==(const BuildSlot&) const = default;
};

// The material of the wall faces of one wall that look into one room (room empty: outside). material is empty
// for the neutral look. slot is the name of its BuildSlot.
struct WallFaceMaterial {
    Id wall;
    Id room;
    std::string material;
    std::string slot;

    bool operator==(const WallFaceMaterial&) const = default;
};

// The materials of one opening that is built; empty strings get the neutral look. The *Slot fields name the
// BuildSlot of each part.
struct OpeningMaterialIds {
    Id opening;
    std::string reveal;
    std::string threshold;
    std::string door;
    std::string frame;
    std::string glass;
    std::string handle;
    std::string revealSlot;
    std::string thresholdSlot;
    std::string doorSlot;
    std::string frameSlot;
    std::string glassSlot;
    std::string handleSlot;

    bool operator==(const OpeningMaterialIds&) const = default;
};

// The materials of one room that is built; empty strings get the neutral look.
struct RoomMaterialIds {
    Id room;
    std::string floor;
    std::string ceiling;
    std::string floorSlot;
    std::string ceilingSlot;

    bool operator==(const RoomMaterialIds&) const = default;
};

// The material of one stair that is built; empty for the neutral look.
struct StairMaterialId {
    Id stair;
    std::string material;
    std::string slot; // the name of its BuildSlot

    bool operator==(const StairMaterialId&) const = default;
};

// The materials of one roof section, per part (RoofPart); empty strings get the neutral look.
struct RoofMaterialIds {
    int index = 0; // RoofBuild::index
    std::string covering;
    std::string underside;
    std::string edge;
    std::string gable;
    std::string parapet;
    std::string glazing;
    // The BuildSlot of each part.
    std::string coveringSlot;
    std::string undersideSlot;
    std::string edgeSlot;
    std::string gableSlot;
    std::string parapetSlot;
    std::string glazingSlot;

    bool operator==(const RoofMaterialIds&) const = default;
};

// The materials of a floor's slab; empty strings get the neutral look.
struct SlabMaterialIds {
    std::string edge;
    std::string well;
    std::string underside;
    // The BuildSlot of each part.
    std::string edgeSlot; // ledge tops too
    std::string wellSlot;
    std::string undersideSlot;

    bool operator==(const SlabMaterialIds&) const = default;
};

// Every material choice on one floor, after the library check.
struct FloorMaterials {
    Id floor;
    std::vector<WallFaceMaterial> wallFaces;   // one per (wall, room) pair on the floor's ring edges, sorted
    std::string wallTop;
    std::vector<OpeningMaterialIds> openings; // in the order of FloorBuild::openings
    std::vector<RoomMaterialIds> rooms;       // in the order of FloorBuild::rooms
    SlabMaterialIds slab;
    std::vector<StairMaterialId> stairs;      // in the order of FloorBuild::stairs
    std::vector<RoofMaterialIds> roofs;       // in the order of FloorBuild::roofs
    std::string wallTopSlot;

    bool operator==(const FloorMaterials&) const = default;
};

// Everything worked out before Blender starts.
struct BuildPlan {
    std::vector<FloorBuild> floors;   // in plan order
    std::vector<BuildAsset> assets;   // each asset an item that is built uses, once, sorted by id
    std::vector<BuildMaterial> materials;     // each usable material the surfaces use, once, sorted by id
    std::vector<FloorMaterials> floorMaterials; // one per entry of floors, in the same order
    // In floor order, then walls, openings, rooms, items, each in plan order; then the material problems,
    // sorted by material id and object.
    std::vector<BuildProblem> problems;
    // Every slot a built surface uses, once, sorted by name. (Not called "slots": Qt defines that word as a
    // macro, and the app includes this header.)
    std::vector<BuildSlot> materialSlots;
    std::vector<std::vector<CollisionShape>> collision; // floorCollision of each entry of floors, same order
    // The generator items, which are never asset items, with their material slots filled in. Their materials
    // are checked and their slots named like those of the surfaces. problems also holds their problems, each
    // where its item stands in the floor's item order and before that item's other warnings. Without generators
    // the library counts as empty, so no item is dropped silently. Without an assets source there is no library:
    // no_library and no items of either kind.
    GeneratorBuildPlan generators;
    // Trim, catalog doors and windows and lights, one entry per entry of floors (BuildFinish.h).
    std::vector<FloorFinish> finish;
    // What the part makers gave (BuildParts.h), with every slot field holding its final slot name: the parts of
    // each entry of floors (same order), the site's parts, the roof cuts (already made in floors[].roofs and in
    // collision), and the strip lights of each entry of floors (the site's go with the first floor).
    std::vector<std::vector<BuildPart>> floorParts;
    std::vector<BuildPart> siteParts;
    std::vector<RoofCut> roofCuts;
    std::vector<std::vector<StripLight>> stripLights;
    // The catalog posts and panels of each entry of floors' railings (RailingAssets.h), same order; their assets
    // are in assets. Problems for them (missing_asset, asset_broken, asset_unmeasured, object the railing) come
    // from the railing maker, so they follow the floor's parts problems.
    std::vector<std::vector<RailingAssetPlacement>> railingAssets;
    // Plan 0.4.1. The catalog assets the part makers placed for each entry of floors (PartAssets.h), same order, and
    // the cutters of the ruin's wall breaks for each entry of floors (Ruins.h), same order. Both are empty for a plan
    // that uses neither.
    std::vector<std::vector<PartAssetPlacement>> partAssets;
    std::vector<std::vector<WallBreak>> wallBreaks;
    // Plan 0.4.3. The spot lights the part makers gave for each entry of floors (BuildParts.h SpotLight, the
    // downlights of ceiling fixtures), same order, the site's with the first floor. Written as the floor's
    // "spot_lights", left out when empty.
    std::vector<std::vector<SpotLight>> spotLights;

    bool operator==(const BuildPlan&) const = default;
};

// Works out the build plan of a project: floorElevations, then for every floor wallSolids, openingBuild for
// each opening (one that does not fit gives opening_does_not_fit), roomBuild for each room (room_not_closed),
// and the items whose asset the source has and is not broken (missing_asset, asset_broken), with itemProblems
// for the rest as warnings. An empty assets source means there is no library: no_library and no items.
// Each floor also gets its stairs (stairLayout; stairProblems, a stair with an error is left out and cuts no
// hole), its slab (slabBuild) and its roofs (floorRoofs), and room floors and ceilings get the stair holes.
// FloorBuild::slabBelow is set on every floor but the lowest, before floorCollision runs.
// Right after its roofs each floor runs every part maker (BuildParts.h) in order, with every floor made so far
// and this one; once every floor is made the makers run once more for the site. A roof cut is made in the roof
// faces of its floor as soon as that floor's roofs exist (a cut of a floor made earlier also works its collision
// out again); a cut that names no built roof section does nothing. A part that breaks the rules of
// schema/blender-job-parts.schema.json (an object name that is taken or not plain, a kind its maker does not
// list, a plan id that is not one, a ring of fewer than 3 points, a prism with top not above bottom, a sweep of
// fewer than 2 sections, a hull of fewer than 4 points, an empty slot, nothing to make) is left out with
// part_invalid (error, object the part's plan id); a strip light with a bad id, a width not above 0, a power
// below 0 or no facing is left out the same way.
// Problems of a floor are in the order walls, openings, rooms, items, stairs, roofs, parts; the site's parts
// follow the last floor's.
// Then the materials of every built surface by Materials.h, each checked with the materials source
// (missing_material, material_broken; such a surface gets the neutral look). An empty materials source means
// there is no library: every surface gets the neutral look, and no_library is reported once in all when the
// plan uses a material. Then the slot of every surface by MaterialSlots.h, after the library check (so a
// missing material counts as the neutral look when names are compared), and floorCollision of every floor.
BuildPlan makeBuildPlan(const Project& project, const BuildAssetSource& assets,
                        const BuildMaterialSource& materials = {});

// The same with the library's generators. Every floor
// also gets its trim (Trim.h, skipped inside the stair footprints and holes), its lights, and the catalog door or
// window an opening's frame names. With choices, rectangular doors and windows with autoFrame and no frame get a
// fitting catalog asset (OpeningAssets.h) by the project's variation seed; the assets they use go into assets like
// the items'.
BuildPlan makeBuildPlan(const Project& project, const BuildAssetSource& assets, const BuildMaterialSource& materials,
                        const GeneratorLibrary* generators, const BuildChoices* choices = nullptr);

// A problem in its file form: {"code", "severity", "message", "floor", "object", "step"}, with null for an
// empty floor or object. The worker's result, build.json and "plynth build --check" all use it.
Json buildProblemToJson(const BuildProblem& problem);

// Says whether a plan has anything to build. InvalidValue "The plan has no walls to build." when no floor
// has a wall.
Status checkBuildable(const Plan& plan);

// How one side face of a slab ring meets the walls, as the job's "side_faces" says it: u the texture u at the face's start,
// slot the slot of a wall face that meets it in one plane (empty for none), flushBottom and flushTop whether a wall face meets
// its bottom or top edge. One entry per ring edge, in the order of SlabPolygonSides.
struct SlabFaceJoinInfo {
    double u = 0.0;
    std::string slot;
    bool flushBottom = false;
    bool flushTop = false;
};

struct SlabPolygonJoinInfo {
    std::vector<SlabFaceJoinInfo> outline;
    std::vector<std::vector<SlabFaceJoinInfo>> holes;
};

// The side face joins of every slab of the plan, one list per entry of plan.floors and one entry per slab polygon. The
// native build reads them where the job writes them.
std::vector<std::vector<SlabPolygonJoinInfo>> slabFaceJoins(const BuildPlan& plan);

// How long one worker step took.
struct BuildStepTime {
    std::string step;
    long long ms = 0;

    bool operator==(const BuildStepTime&) const = default;
};

// What the worker made.
struct BuildCounts {
    int wallSolids = 0;
    int openingsCut = 0;
    int fills = 0;
    int rooms = 0;
    int items = 0;
    int materials = 0; // Blender materials made for built surfaces, library and neutral: one per slot
    int slabs = 0;     // slab meshes made
    int stairs = 0;    // stair meshes made
    int roofs = 0;     // roof section meshes made
    int collision = 0;  // collision meshes made: pieces, hulls, item and generator item hulls
    int generators = 0; // items built by generators; 0 when the result or report has no count

    bool operator==(const BuildCounts&) const = default;
};

}
