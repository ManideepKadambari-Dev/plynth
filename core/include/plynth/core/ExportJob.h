#pragma once

#include "BlenderJob.h"
#include "Build.h"
#include "ExportBudget.h"
#include "BuildGeometry.h"
#include "BuildJob.h"
#include "Exporter.h"
#include "Kit.h"
#include "LightBudgetPlan.h"
#include "PartSlots.h"
#include "catalog/MaterialInfo.h"
#include "Project.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The export job core sends to the Blender worker, and the result it reads back (task kExportTask, see
// BlenderJob.h for the envelope). The worker opens build/building.blend (never saving it), so hand edits the
// user made there are exported too (DESIGN.md section 7.13), makes the objects ready for the job's profile, runs
// the quality checks of that profile (DESIGN.md section 7.17) and writes the FBX files and Textures/ into an
// empty staging folder. Core moves them into place afterwards (Export.h).
//
// Profiles (owner, 2026-11-27): the build is the same for every use, and the export profile decides what the
// worker makes of it. Profiles are registry entries on the Blender side too (blender/plynth/exporting/profiles/,
// one file each); core names one by id in "profile".
//   plain   the Export button and "plynth export": an FBX for any use. Objects keep the build's plain names
//           (Name rules below), no collision mesh is written, materials keep their slot names, textures are
//           <Material>_<Channel>.<ext>. No kit and no gameplay data. Checks: build_current, build_complete,
//           scale, transforms, naming (plain rules), uvs, texel_density, triangles, topology, materials, groups,
//           fbx_scale.
//   unreal  what the Unreal Engine link sends (EngineLink.h, UnrealLink.h): every group's objects joined into
//           one mesh, SM_<Stem> for a single export or SM_<Stem>_<Group name> for a grouped one (characters other
//           than letters, digits and "_" as "_"), with every collision piece of its objects as
//           UCX_<mesh>_<NN>; textures T_<Material>_<Channel>.<ext>; the kit when asked (kit pieces SM_Kit_<id>
//           stay one mesh each). Every check, the naming check with the SM_ and UCX_ rules, collision and
//           kit_file included.
// Both write with the one FBX profile of blender/plynth/exporters/fbx.py (metres, Y up, applied transforms),
// so every group shares the building origin.
//
// Name rules. The build names every object plainly, with no engine prefix: <floor>_Walls, <floor>_Slab,
// <floor>_<stair>_Stair, <floor>_Roof_<NN>, <asset>_<item>, <generator>_<item>, <floor>_Skirting and so on
// (BuildJob.h), and its collision meshes <object>_Collision_<NN>, plynth_kind "collision", in the collection
// "Collision". A building.blend made before this rule (names starting with SM_, collision UCX_) exports the
// same: the prepare step drops a leading "SM_" and finds collision by plynth_kind, never by name.
//
// Params, schema/blender-job.schema.json "export":
//   {"project": {"name": "Flat", "folder": "D:/Projects/Flat"},
//    "profile": "plain" or "unreal",
//    "blend_file": "D:/Projects/Flat/build/building.blend",
//    "output_folder": "D:/Projects/Flat/export/.staging", "textures_folder": "Textures",
//    "groups": [{"id": "building", "file": "Flat.fbx", "kinds": [], "ids": [],
//                "name": "Flat", "members": [{"kind": "walls", "id": "f1"}, {"kind": "slab", "id": null}],
//                "rest": false}],
//              (name, members and rest are optional in the schema and always written by core;
//               an id of null is an empty ExportMember::id; Exporter.h says which group an object goes to)
//    "materials": [...the "materials" list of build/materials.json, each catalog material with "tile_size":
//                  {"width", "height"}: the built one, else the library's, else left out...],
//    "part_slots": [{"name": "Wall_w3_Left", "object": "f1_Walls", "match": {"wall": "w3", "side": "left"}},
//                   {"name": "WallTop_f1", "object": "f1_Walls", "match": {"top": true}},
//                   {"name": "Floor_r1", "object": "f1_r1_Floor", "match": {}},
//                   {"name": "Fascia_f1_00", "object": "f1_Roof_00", "match": {"slot": "Fascia"}},
//                   {"name": "Roof_f1_00_01", "object": "f1_Roof_00", "match": {"roof_face": 1}}, ...],
//    (partSlotsToJob of partSlots, PartSlots.h; optional in the schema, missing means none)
//    "expected_bounds": {"min": [x, y, z], "max": [x, y, z]} or null,
//    "build": {"report_found": true, "plan_changed": false, "problems": [buildProblem, ...]},
//    "limits": {"object_triangles": 1000000, "total_triangles": 10000000, "low_texel_density": 256,
//               "texel_warning_ratio": 0.5, "texel_fail_ratio": 0.25, "bounds_tolerance": 0.001,
//               "hidden_face_gap": 0.02},
//    "shaping": {"remove_hidden_faces": true, "instances": false, "split_by_floor": false,
//                "translucent_apart": false, "max_mesh_slots": 0, "pack_orm": false,
//                "instances_file": null or "Flat_Instances.fbx",
//                "floors": [{"id": "f1", "bottom": 0.0, "top": 3.0}],
//                "translucent_slots": ["Living_Glass", "Glass_o3"],
//                "lighten": false, "share_repeats": false (each only when off),
//                "atlas": true, "trim_sheet": true, "bake_wear": true, "split_interior": true, "exterior_only": true, "glass_together": true, "surfaces_apart": true, "merge_parts": true (each only when on),
//                "fake_interiors": {"source": "rooms" or "folder", "folder": null or path, "cell": 1024} (only when on)},
//    "texture_budget": {"max_size": 2048 or null, "small_item_max_size": 1024 or null, "small_item_size": 0.5},
//    "force": false, "write": true,
//    "format": "glb" (only when not "fbx"), "embed_textures": true (only when true),
//    "kit": null or {"file": "Flat_Kit.fbx", "fill_openings": true,
//                    "bevel": {"width": 0.01, "segments": 2},
//                    "pieces": [{"id": "Wall_50x300x20_3f9a07", "mesh": "SM_Kit_Wall_50x300x20_3f9a07",
//                                "kind": "wall", "wall_solids": [wallSolid with kit rings], "openings": [opening],
//                                "fills": ["o3"], "collision": [{"outline", "bottom", "top"}]}],
//                    "placements": [{"piece": "Wall_50x300x20_3f9a07", "floor": "f1", "wall": "w2",
//                                    "location": [x, y, z], "rotation_z": radians}]}}
//   (kit is optional in the schema: missing means null. Each piece is in its own frame, Kit.h; wall_solids and
//    openings have the build job's form (BuildJob.h), and ring edges may have "kit_cut": true. fills lists the
//    openings whose door or window this piece gets.)
//
// shaping is ExportSettings::shaping; floors are the plan's floors, bottom the elevation and top the elevation
// plus the ceiling height, in plan order; translucent_slots are the shared and part slot names whose material is
// translucent by exportMaterialSet's blend rule (ExportMaterials.h), so the worker and the materials file agree;
// instances_file is exportFileStem + kInstancesFileSuffix when instances is on, else null. shaping also gets
// "nanite", "lod_count", "collision" and "extras" from the quality target, each only when it differs from the
// full target's (true, kDefaultLodCount, "simple", none). texture_budget comes from the project's budget, a cap of
// null meaning full size; small_item_size is kSmallItemSize.
//
// What the worker does, in order (blender/plynth/exporting/, one registered step per file):
//   open_blend      opens blend_file; no mesh with a plynth_kind in it is no_geometry
//   prepare         makes item instances real and joins each item's parts into one mesh named after the item
//                   object (<asset>_<item>); gives every mesh its own data; applies every transform and clears
//                   parents, so every object sits at the building origin with an identity transform and all
//                   files line up (DESIGN.md section 7.16); finds collision meshes by plynth_kind "collision"
//                   and drops a leading "SM_" from the names of an older build
//   part_slots      (order 25) for every object the job's part_slots name: each face takes the first entry of
//                   its object that matches (PartSlots.h, PartMatch), and gets a copy of its shared slot's
//                   material named after the part slot, with the custom property plynth_base_slot holding the
//                   shared slot's name; the copy keeps the images and every other custom property. Each object's
//                   slots are then in name order. Faces no entry takes keep the shared slot. Both profiles.
//                   Objects of an older building.blend without plynth_wall on their faces keep their shared
//                   slots, and the check part_slots warns
//   name_objects    by the profile: plain drops the collision meshes and keeps every mesh's plain name;
//                   unreal names every mesh SM_<name> and every collision mesh UCX_<its mesh>_<NN>. In both,
//                   characters other than letters, digits and "_" become "_", a name already taken gets _2, _3
//                   and so on, furniture materials become <Asset>_<material name> so two assets never share a
//                   slot name, and built slots keep their names (MaterialSlots.h). The scene checks see each
//                   built object on its own
//   kit_pieces      (order 35) when kit is not null: makes every piece's meshes in a collection "Kit" away from
//                   the building (the build's wall, cut, fill and bevel code on the piece's solids and openings;
//                   kit cut edges not bevelled), names them by mesh, gives them the materials of their slots
//                   from building.blend, and makes their UCX_ meshes; plynth_kind "kit", plynth_id the piece id.
//                   They are checked with everything else and never go into a group. Only the unreal profile
//                   gets a kit
//   textures        copies every image the exported materials use into output_folder/Textures/ and points the
//                   image nodes at the copies, each name starting with the profile's prefix (none for plain, T_
//                   for unreal): <Material>_<Channel>.<ext> for a catalog material (material id in PascalCase;
//                   channels BaseColor, Normal, Roughness, Metallic, Opacity, Occlusion), the slot name instead
//                   of the material for a neutral look, <Asset>_<Material>_<Channel> for a furniture material's
//                   maps (AssetInfo.h; full size, never the preview copies), <material name>_<image file stem>
//                   for anything a user added by hand in building.blend; a name already taken gets _2, _3 and so
//                   on; a file is copied byte for byte and once, however many materials use it
//                   (a part slot's copy is named like its shared slot's material, so one catalog material still gives
//                   one set of files)
//   checks          runs every quality check of phase "scene" that the profile lists
//   finish_objects  (order 55) by the profile, and only when the files will be written: plain leaves every object
//                   as it is; unreal joins the meshes of each group into one mesh named after the group's file,
//                   SM_<Stem> for a single export or SM_<Stem>_<Group> for a grouped one, with the group's
//                   collision meshes as UCX_<that mesh>_<NN>; lights stay apart, kit pieces are left alone, and
//                   a group's collision without any mesh is left out
//   write_fbx       when write is true and no scene check failed (or force is true): every group into its
//                   file in output_folder, with the one FBX profile and relative texture paths; a group that
//                   gets no object is not written and is listed in empty_groups
//   write_kit       (order 65) when kit is not null and write_fbx wrote: every kit piece and its collision into
//                   kit.file in output_folder, with the same profile
//   file_checks     runs every check of phase "file" that the profile lists on the written files; skipped when
//                   nothing was written
// The steps below were added for the game budget and the engine links (ExportBudget.h):
//   instances       (order 15) only with shaping.instances: every collection instance of an asset (items, door and
//                   window assets, railing assets) that two or more placements use is taken out of
//                   the scene before prepare and joined once, at the asset's own origin, into one mesh of
//                   plynth_kind "instance"; a placement that turns the asset inside out uses a second, mirrored
//                   mesh, so every placement matrix has a positive determinant. An asset used once stays where it
//                   is. Instance meshes are never in a group, never joined and never split. It always lists the
//                   items for the output
//   hidden_faces    (order 23) only with shaping.remove_hidden_faces, before part_slots: on walls, slab, floor,
//                   ceiling, roof and stair objects only, a face goes when every sample point of it is covered by
//                   an opaque face within hidden_face_gap, or lies inside a closed solid. A face partly hidden
//                   stays whole. A wall face against a slab face and a slab face against a wall face both stay, so
//                   both stay closed along the floor line (issue 287). Counts the faces it removed
//   hidden_part_faces (order 23.5) with the same switch, after hidden_faces: on item meshes only,
//                   a face goes when it is part of a closed object with its normals out and every triangle of
//                   it lies completely against an opaque building face that faces it (within 1 mm), found by
//                   cutting the triangle out of the touching building triangles exactly. The underside of a
//                   piece of furniture on a floor, the back of a thing on a wall. An open model is never
//                   touched. Adds to hidden_faces_removed and hidden_triangles_removed. Kit pieces keep the faces on
//                   their cut lines: a render of the assembled kit showed hairline leaks at the seams without them
//   seams           (order 23.8) always, after hidden_part_faces: on the same walls, slab, floor, ceiling, roof and
//                   stair objects, a point within 1e-5 m of a point of another of them is moved onto it, and every
//                   edge with a point of any of them lying on it (within 1e-5 m, between its ends) is split there, so
//                   no T junction is left where walls meet a slab (issue 287). The shape does not change. For unreal,
//                   finish_objects then welds the open edges that lie on each other in every joined mesh, keeping
//                   them sharp so the shading stays as it was
//   trim_sheet      (order 38) only with shaping.trim_sheet: the pictures of trim objects (skirting, cornice, casing, sill,
//                   railing, guard) go on shared sheets as wide as the pictures, each cut to the rows its faces use
//                   with true neighbour rows around, so no picture is made smaller. The first material of a sheet
//                   holds it; the others' faces move to it. Written into a scratch folder the textures step copies
//   atlas           (order 39) only with shaping.atlas: the pictures of small placed assets (largest side at most
//                   texture_budget.small_item_size) go on atlas pages by shelves, each at its own size with its edge
//                   repeated around it; a page grows to a power of two up to 8192, then more pages follow
//   fake_interiors  (order 12) only with shaping.fake_interiors: before any step changes the scene, a one point
//                   picture of each of the largest rooms (at most 8, rendered with Eevee from outside the long wall,
//                   which is cut away) or the pictures of the folder go into Textures/T_<Stem>_Interiors.png, and
//                   <Stem>_interiors.json says the grid, room count, room size and back wall fraction. The result's
//                   "interiors": {"rooms", "atlas", "columns", "rows", "room_size", "file"}
//   bake_wear       (order 54.5) only with shaping.bake_wear: every mesh gets the corner colour layer Plynth_Shape, red
//                   occlusion, green edge, blue thickness, alpha 1
//   interior_split  (order 28) only with shaping.split_interior or shaping.exterior_only: tells every face of every
//                   building mesh inside (1) or outside (0) in the integer face attribute plynth_inside. Wall faces
//                   by the room they look into (a wall that looks into a room on both sides is an inside wall and is
//                   inside whole; on any other wall the faces that look into a room are inside, and its cut faces,
//                   tops and ends that look into no room are outside), items are
//                   inside, floors, ceilings, slabs, roofs and stairs by what a ray from a face can reach (outside when any ray from
//                   any of its sample points gets out of the building), doors and windows by the wall they stand in,
//                   every other part is outside. With split_interior each mesh with faces of both kinds is cut in two:
//                   the outside faces stay in the object under its name, the inside faces go into <name>_Inside, and
//                   every mesh gets the custom property plynth_zone. The engine profile then joins the two apart
//                   (SM_<Stem>_<floor> and SM_<Stem>_<floor>_Inside, floors always on) and each mesh of the result says
//                   its "zone". Without split_interior no object changes. The result's "interior_split" holds the counts
//   exterior_only   (order 63) only with shaping.exterior_only, after the group files were written: copies the outside
//                   faces of every written mesh (an inside object is left out), closes every opening of an outside wall
//                   with a flat back plane at the depth of its inside edge, in the slot Window_Back, joins them into
//                   one mesh named <prefix><Stem>_Exterior (glass and too many slots cut apart as the profile does for
//                   the group files), and writes <Stem>_Exterior.<format> and <Stem>_exterior.json beside the group
//                   files. The building's own files and meshes are not changed. The result's "exterior" names both
//   textures        as above, and: with a cap set, a picture larger than it is written at the cap and sides go
//                   to a power of two (no cap: every picture keeps its size), the cap is texture_budget.small_item_max_size for pictures only small items use and max_size
//                   for the rest, files of the same content are written once, and with shaping.pack_orm a
//                   material with two or more of its occlusion, roughness and metallic maps gets one
//                   <prefix><Material>_ORM.png in place of those maps, packed without loss: at the largest size
//                   of its maps (then capped like any picture), no map made smaller, 16 bits a channel when a map
//                   has more than 8, a missing map filled with its constant. Source pictures are never changed
//   finish_objects  for unreal, with shaping.split_by_floor each joined group is one mesh per floor
//                   (<group mesh>_<floor id>), with shaping.translucent_apart faces with a slot of
//                   translucent_slots go to <name>_Glass, and with max_mesh_slots above 0 a mesh with more slots
//                   is cut into _2, _3 and so on, each with at most that many
//   write_instances (order 66) when instance meshes were made and write_fbx wrote: every instance mesh and its
//                   collision into shaping.instances_file in output_folder, each at the origin
//
// A check never stops the job: it reports pass, warning, fail, skipped or error (it raised). The job fails only for errors such as
// a missing blend file (import_failed), no_geometry or export_failed.
//
// Quality checks (blender/plynth/quality/, one registered file each, in this order). Each names the profiles it
// runs for; collision, kit_file, instances_file and part_collision run for unreal only, every other check for both:
//   build_current   "Build is up to date": fail when the plan changed since the build or there is no build
//                   report
//   build_complete  "Build is complete": fail for every error of the last build (left out items, cuts that
//                   failed, rooms that do not close, slabs, stairs and roofs that could not be made); each finding
//                   names its plan id
//   scale           "Scale and units": fail unless the scene is metric with unit scale 1 and the bounds of the
//                   walls match expected_bounds within bounds_tolerance
//   transforms      "Pivots and applied transforms": fail for an exported object whose transform is not the
//                   identity, or that has a parent
//   naming          "Naming": fail for a mesh name that breaks the profile's rule (unreal: building meshes
//                   start with SM_ and collision meshes with UCX_; plain: no name starts with SM_ or UCX_), a
//                   repeated name, a character other than letters, digits and "_", a collision mesh whose object
//                   is not exported, a slot or texture name breaking the same rules
//   uvs             "UVs": fail for any mesh with faces and no UV map, textured or not (the message says which);
//                   warning for faces whose UVs have no area, and
//                   for furniture whose UVs overlap (building surfaces tile on purpose, so they are not
//                   checked for overlap)
//   texel_density   "Texture sharpness": pixels per metre of each material's base color on the surfaces it
//                   covers; warning below low_texel_density, below texel_warning_ratio of the median, and
//                   also (worded as far blurrier) below texel_fail_ratio of the median; it never fails;
//                   constant images (kConstantMapSize) are skipped
//                   (part slot copies count as their shared slot, plynth_base_slot, so the median is the same as
//                   before)
//   triangles       "Triangle counts": fail for a mesh with no triangles; warning above object_triangles for
//                   one mesh or total_triangles in all
//   topology        (order 82) "Clean topology": warning for a building mesh with sliver triangles (long and very
//                   thin, small area) or points on another face's edge inside its ends, naming the object and
//                   the counts; pass otherwise
//   materials       "Materials and textures": fail for a mesh without materials, a face on an empty slot, a
//                   slot with the neutral look (no material assigned, or one that failed to load), an image
//                   file that is missing, or a base color that is not an image (a procedural material: Plynth
//                   cannot bake it, because baking needs Cycles)
//   part_slots      (order 85) "Material slots per part": warning when a built object of kind walls, floor,
//                   ceiling, slab, roof, stair, railing, guard, trim, door or window kept a shared slot because
//                   building.blend has no part information ("Build again to get one material slot per wall face
//                   and part."), pass otherwise
//   collision       "Collision", unreal only: fail for a mesh of plynth_kind walls, floor, slab, stair, roof,
//                   item, kit or generator without a UCX_ mesh, each object on its own, so every roof section
//                   needs one (ceilings, thresholds and door and window fills need none), and for a UCX_ mesh
//                   that is not closed or not convex
//   groups          (order 105) "Groups": fail for a building object no group takes, naming it; warning
//                   for each group that gets no object (it is not written); pass otherwise
//   fbx_scale       phase "file": reads each written group FBX back into an empty scene; fail unless the walls'
//                   bounds (over all files together) match expected_bounds within bounds_tolerance and each
//                   file's object count matches
//   kit_file        (order 120) phase "file", "Modular kit", unreal only: skipped without a kit or when
//                   nothing was written; reads kit.file back; fail unless every piece's mesh is in it once, at
//                   the origin, with at least one UCX_ mesh
//   instances_file  (order 125) phase "file", unreal only: skipped without an instances file
//   part_collision  (order 130) phase "file", "Part collision", unreal only: skipped without part models; reads
//                   every parts file back; fail when a part model that should have collision has no UCX_ mesh, one
//                   that should have none has one, or the file does not hold a model once; warning when a
//                   collision mesh reaches more than 5 cm past its mesh's box or the collision covers under 40
//                   percent of it
//
// Output in the result, schema/blender-result.schema.json "exportOutput":
//   {"written": true,
//    "files": [{"group": "building", "file": "Flat.fbx", "objects": 40, "triangles": 18200}],
//    "textures": ["OakPlanks_BaseColor.jpg", ...] (T_OakPlanks_BaseColor.jpg for unreal),
//    "objects": 40, "triangles": 18200, "collision_objects": 31,
//    "checks": [{"id": "naming", "name": "Naming", "phase": "scene", "status": "pass", "message": "...",
//                "findings": [{"object": "f1_Walls", "plan_id": "w3", "message": "..."}]}],
//    "steps": [{"step": "open_blend", "ms": 410}, ...],
//    "empty_groups": ["furniture_r4"],
//    "part_slots": [{"name": "Wall_w3_Left", "base": "Living_Wall", "object": "f1_Walls"}, ...],
//    "kit": null or {"file": "Flat_Kit.fbx", "pieces": 14, "objects": 40, "triangles": 3100},
//    "texture_files": [{"file": "T_OakPlanks_BaseColor.jpg", "width": 2048, "height": 2048,
//                       "source_width": 4096, "source_height": 4096, "bytes": 2400000, "packed": []}],
//    "items": [{"name": "chair_oak", "kind": "asset", "placed": 12, "instanced": true, "small": false,
//               "triangles": 3400}],
//    "instances": null or {"file": "Flat_Instances.fbx", "objects": 16, "triangles": 41000,
//                          "meshes": [{"name": "SM_ChairOak", "slots": 2, "triangles": 3400, "translucent": false,
//                                      "asset": "chair_oak", "kind": "item", "mirrored": false,
//                                      "placements": [{"id": "i3", "group": "furniture_r4",
//                                                      "matrix": [16 numbers]}]}]},
//    "hidden_faces_removed": 1340, "hidden_triangles_removed": 2100,
//    "weight": {"before": counts, "after": counts, "cuts": {...}} (optional, ExportBudgetReport.h)}
// files items also hold optional "slots" (the material slots over the file) and "meshes" (each mesh with its
// "name", "slots", "triangles" and "translucent"). texture_files, items, instances, hidden_faces_removed, hidden_triangles_removed, slots
// and meshes are optional in the schema; missing reads as none or zero. texture_files is empty when written is
// false. items lists every asset (by plynth_asset) and generator item, with triangles of one placement. objects
// and triangles of the output still count the building objects only; instances has its own counts.
// files and textures are empty when written is false. findings holds at most kMaxQualityFindings entries per
// check; the message then says how many there were. empty_groups and kit are optional in the schema (missing
// reads as none); kit is null unless the kit was written. objects, triangles and collision_objects count the
// building objects only, not the kit; collision_objects is 0 for the plain profile.
// part_slots lists each part slot that got a face (UsedPartSlot, PartSlots.h); for the unreal profile object is
// the joined group mesh. Optional in the schema; missing reads as none.

inline constexpr std::string_view kExportTexturesFolder = "Textures";
inline constexpr int kMaxQualityFindings = 50;

// The numbers the checks use. One place, passed in the job.
inline constexpr long long kObjectTriangleWarning = 1000000;
inline constexpr long long kTotalTriangleWarning = 10000000;
inline constexpr double kTexelWarningRatio = 0.5;
inline constexpr double kTexelFailRatio = 0.25;
inline constexpr double kBoundsTolerance = 0.001; // metres

enum class QualityStatus {
    Pass,    // "pass"
    Warning, // "warning": does not block
    Fail,    // "fail": blocks the export unless it is forced
    Skipped, // "skipped": did not run (a file check when nothing was written)
    Error,   // "error": the check itself broke (issue 186); never blocks, the message names the check and the log
};

std::string_view qualityStatusName(QualityStatus status);
std::optional<QualityStatus> qualityStatusFromName(std::string_view name);

enum class QualityPhase {
    Scene, // "scene": on the objects ready to export, before writing
    File,  // "file": on the written files
};

std::string_view qualityPhaseName(QualityPhase phase);
std::optional<QualityPhase> qualityPhaseFromName(std::string_view name);

// One thing a check found.
struct QualityFinding {
    std::string object; // the exported object or slot it is about; empty for none
    Id planId;          // the plan id the app can select; empty for none
    std::string message;

    bool operator==(const QualityFinding&) const = default;
};

struct QualityCheckResult {
    std::string id;      // for example "naming"
    std::string name;    // for example "Naming"
    QualityPhase phase = QualityPhase::Scene;
    QualityStatus status = QualityStatus::Pass;
    std::string message; // one plain sentence
    std::vector<QualityFinding> findings;

    bool operator==(const QualityCheckResult&) const = default;
};

// What the last build says, for the build_current and build_complete checks.
struct ExportBuildState {
    bool reportFound = false;
    bool planChanged = true;
    std::vector<BuildProblem> problems;

    bool operator==(const ExportBuildState&) const = default;
};

struct ExportBounds {
    Vec3 min;
    Vec3 max;

    bool operator==(const ExportBounds&) const = default;
};

// The world bounds of every wall solid of the project (wallSolids of each floor raised from its elevation to its
// height). Empty when the plan has no walls.
std::optional<ExportBounds> expectedWallBounds(const Project& project);

// Issue 241, incremental export. Job "reuse": {"folder": absolute path of the last export's output folder,
// "files": {"<file>": "<hash>"}, "textures": {"<file inside Textures/>": "<source_hash>"}}. The worker still opens
// building.blend and runs every step that decides a mesh; before writing a file whose hash equals files[file] it
// copies folder/file into the staging folder, and before making a picture whose source hash equals textures[file]
// it copies folder/Textures/file. A missing or unreadable old file is written as usual. The output is byte for byte
// what a full export writes, so a reused file never differs from a written one.
struct ExportReuse {
    std::filesystem::path folder;
    std::map<std::string, std::string> files;
    std::map<std::string, std::string> textures;

    bool operator==(const ExportReuse&) const = default;
};

// The export profiles above. Names in files: "plain", "unreal".
enum class ExportProfile { Plain, Unreal };

std::string_view exportProfileName(ExportProfile profile);
std::optional<ExportProfile> exportProfileFromName(std::string_view name);

// The reuse record of the last good export in an output folder: its report (export_report.json) when it was
// exported, has the same profile and file format, and lists hashes. Empty otherwise. runExport calls it when the
// request's reuse is true.
std::optional<ExportReuse> exportReuseFrom(const std::filesystem::path& outputFolder, ExportProfile profile, std::string_view format);

struct ExportSettings {
    bool force = false; // write even when checks fail (DESIGN.md section 7.17: "unless the user overrides them")
    bool write = true;  // false runs the checks only and writes nothing
    ExportProfile profile = ExportProfile::Plain;
    ExportShaping shaping;  // hidden faces only by default; an engine link fills the rest (UnrealLink.h)
    ExportBudget budget;    // runExport overwrites it with the project's budget; the job's texture_budget
    // Issues 183 and 184, plain profile only (an engine link sets neither). The file format by its ExportFormat id
    // (ExportFormat.h), job "format", written only when not "fbx"; and the textures inside the file, job
    // "embed_textures": true, written only when true and ignored for a format that always embeds.
    std::string format = "fbx";
    bool embedTextures = false;
    // 0.5.4, plain profile only. Job "lod_groups": true, written only when true: the worker writes the simpler distance
    // versions of the meshes that are worth it into the same file as an LOD group (FBX LodGroup, or named nodes in a GLB).
    bool lodGroups = false;
    // Issue 252. The light budget worked out from the gameplay data (LightBudgetPlan.h); core fills it before the job
    // is made. Empty (not enabled) writes nothing.
    LightBudgetPlan lights;
    // Issue 241. What the last good export in the same output folder wrote, so the worker copies a file whose hash is
    // unchanged instead of writing it again. Empty: everything is written (no last export, another profile or
    // format, or the request's reuse is false). Job key "reuse", written only when set.
    std::optional<ExportReuse> reuse;

    bool operator==(const ExportSettings&) const = default;
};

// Makes the export job: the envelope of makeBlenderJob with task kExportTask and the params above. blend_file is
// projectFolder/build/building.blend, output_folder is stagingFolder, profile is settings.profile. Paths are
// absolute, UTF-8, forward slashes. The plain profile always writes "kit": null. kit null writes "kit": null; otherwise kit.file is exportFileStem(project name) + kKitFileSuffix,
// fill_openings and bevel are the build's defaults (BuildSettings). A materials entry's "tile_size", for the kit
// UVs, is its BuiltMaterial::tileSize, the size it was built with, which always wins. tileSizes (catalog material
// id to tile size in metres, from the library) is only used for an entry that has none. partSlots null or
// empty writes no "part_slots". translucentSlots null or empty writes "translucent_slots": [].
Json makeExportJob(const Project& project, const std::vector<ExportGroup>& groups,
                   const std::vector<BuiltMaterial>& materials, const ExportBuildState& build,
                   const ExportSettings& settings, const std::filesystem::path& projectFolder,
                   const std::filesystem::path& stagingFolder, std::string_view jobId,
                   const std::filesystem::path& resultFile, const ModularKit* kit = nullptr,
                   const std::map<std::string, TileSize>* tileSizes = nullptr,
                   const std::vector<PartSlot>* partSlots = nullptr,
                   const std::vector<std::string>* translucentSlots = nullptr);

// One file the worker wrote.
struct ExportFileOutput {
    std::string group;
    std::string file; // the file name inside the staging folder
    long long objects = 0;
    long long triangles = 0;
    std::string name; // the group's name; filled by core from its groups, never read from the result
    std::string role; // "parts" for a group's file of Plynth-made parts (issue 169); empty for the shell's file
    int slotCount = 0;                    // material slots over the file's meshes; 0 when the result has none
    std::vector<ExportMeshOutput> meshes; // each mesh of the file in file order; empty when the result has none
    // Issue 241, incremental export. hash: SHA-1 of what decides the file's bytes (the sorted hashes of its meshes and
    // collision meshes, their names and slot names, the format, embed_textures and the worker's maker version), 40 hex
    // digits, empty when not worked out ("hash"). reused: the worker copied the last export's file ("reused", only when true).
    std::string hash;
    bool reused = false;

    bool operator==(const ExportFileOutput&) const = default;
};

// One library asset (and variant) the parts file places (issue 169): what the engine needs to make its slots.
struct ExportPartsAsset {
    std::string asset;
    std::string variant; // empty for the plain asset
    std::vector<std::string> hiddenParts;
    std::map<std::string, std::string> materials; // slot material name to library material id

    bool operator==(const ExportPartsAsset&) const = default;
};

// One picture of a library asset's materials, for the performance report: the image's name and what it takes in an
// engine before compression.
struct ExportAssetTexture {
    std::string key;
    long long memory = 0;

    bool operator==(const ExportAssetTexture&) const = default;
};

// What the performance report counts for one library asset mesh (an asset and variant) in the parts file: the slots
// and triangles of one placement, its pictures, and the floor of every placement. triangles is -1 when it was not
// measured. The mesh itself is in the engine's library, not in the export.
struct ExportPartsMesh {
    std::string mesh;
    std::string asset;
    std::string variant;
    int slotCount = 0;
    long long triangles = -1;
    std::vector<ExportAssetTexture> textures;
    bool texturesUnknown = false;          // a picture could not be sized, so textures leaves it out
    std::vector<std::string> floors;       // one entry for each placement

    bool operator==(const ExportPartsMesh&) const = default;
};

// The parts file the worker wrote (issue 169): <Stem>_parts.json, every library asset placement.
struct ExportPartsOutput {
    std::string file; // the file name inside the staging folder
    long long placements = 0;
    std::vector<ExportPartsAsset> assets;
    std::vector<ExportPartsMesh> meshes; // empty when the result has none

    bool operator==(const ExportPartsOutput&) const = default;
};

// The kit file the worker wrote.
struct ExportKitOutput {
    std::string file; // the file name inside the staging folder
    int pieces = 0;
    long long objects = 0; // piece meshes and their collision
    long long triangles = 0;
    std::vector<ExportMeshOutput> meshes; // each piece mesh, for the performance report; empty when the result has none
    std::vector<std::string> covers; // the kinds of object the group files no longer hold ("walls", "floor", "ceiling")
    std::vector<std::string> merged; // the pieces whose placements the worker joined into the shell (mergeParts), by id

    bool operator==(const ExportKitOutput&) const = default;
};

// The end of the names of the moving pieces' FBX file and data file, next to the group files in export/.
inline constexpr std::string_view kOpeningsFileSuffix = "_Openings.fbx";
inline constexpr std::string_view kOpeningsDataSuffix = "_openings.json";

// The end of the stem of the outside only version's file and of its data file, next to the group files in export/.
inline constexpr std::string_view kExteriorFileStemSuffix = "_Exterior"; // <Stem>_Exterior.<format>
inline constexpr std::string_view kExteriorDataSuffix = "_exterior.json";

// The outside only version of the building (issue 256): <Stem>_Exterior.<format> and its data file, as the worker wrote
// them (shaping.exterior_only). The data file lists each mesh with its hash, slot names and triangles.
struct ExportExteriorOutput {
    std::string file;      // the mesh file name inside the staging folder
    std::string data;      // the JSON file beside it
    int meshes = 0;
    long long triangles = 0;
    long long backPlanes = 0; // openings closed with a back plane

    bool operator==(const ExportExteriorOutput&) const = default;
};

// How the faces were told inside from outside (issue 123), when the job asked for the split or the outside only version.
struct ExportInteriorSplit {
    long long insideFaces = 0;
    long long outsideFaces = 0;
    long long insideTriangles = 0;
    long long outsideTriangles = 0;
    long long splitObjects = 0;                 // meshes cut in two; 0 unless the job asked for the split
    std::vector<std::string> insideOpenings;    // plan ids of the doors and windows in inside walls

    bool operator==(const ExportInteriorSplit&) const = default;
};

// The file of the door leaves and window sashes that swing, and its data file, as the worker wrote them (the
// unreal profile only).
struct ExportOpeningsOutput {
    std::string file; // the FBX file name inside the staging folder
    std::string data; // the JSON file beside it that says where each piece hinges
    int pieces = 0;
    long long triangles = 0;

    bool operator==(const ExportOpeningsOutput&) const = default;
};

// The export task's result, read and checked. BadFile when a field is missing or has the wrong type, a status or
// phase is unknown, or a file name has a folder in it.
struct ExportWorkerOutput {
    BlenderResultHeader header;
    bool written = false;
    std::vector<ExportFileOutput> files;
    std::vector<std::string> textures; // file names inside Textures/
    long long objects = 0;
    long long triangles = 0;
    long long collisionObjects = 0;
    std::vector<QualityCheckResult> checks;
    std::vector<BuildStepTime> steps;
    std::vector<std::string> emptyGroups;  // group ids that got no object; empty when the result has none
    std::vector<UsedPartSlot> partSlots;   // the part slots that got a face; empty when the result has none
    long long lightmapMeshes = 0;          // meshes that got a lightmap UV map; 0 when the result has none
    long long lodMeshes = 0;               // meshes that got simpler distance versions
    long long lodFiles = 0;                // the distance version files written into Textures/Lods
    std::vector<long long> lodTriangles;   // result "lods"."level_triangles": triangles of the meshes that have each level
    std::optional<ExportKitOutput> kit;    // empty unless the kit was written
    std::vector<ExportTextureOutput> textureFiles; // the pictures written, with sizes; empty when none
    std::vector<ExportItemOutput> items;           // every asset and generator item, one placement's triangles
    std::vector<ExportLightOutput> lights;         // the lights the export holds; empty when the result has none
    std::optional<ExportInstancesOutput> instances; // empty unless an instances file was written
    std::optional<ExportPartsOutput> parts;         // empty unless the job had parts_apart (issue 169)
    long long hiddenFacesRemoved = 0;
    long long hiddenTrianglesRemoved = 0; // the triangles those faces made
    // Issues 121, 122 and 161. The result's "sheets": what the atlas, the trim sheets and the baked wear did, as the
    // worker wrote it, under "atlas", "trim_sheet" and "bake_wear", each only when that switch was on. Empty when
    // the result has none.
    std::optional<Json> sheets;
    std::optional<ExportOpeningsOutput> openings; // empty unless the moving pieces were written
    std::optional<ExportFarOutput> farOutput;           // issue 124: empty unless the far version was written
    long long culledProps = 0;                    // issue 258: props that got a cull distance; 0 when the result has none
    std::optional<ExportExteriorOutput> exterior; // empty unless the outside only version was written (issue 256)
    std::optional<ExportInteriorSplit> interiorSplit; // empty unless the worker told the faces apart (issue 123)
    // Issue 182. The result's "weight" (exportWeightToJson without "file_bytes", which core adds); empty when the
    // result has none.
    std::optional<ExportWeight> weight;
    // Issue 182. "texture_names": pictures of equal content written once, the file name stem a material's channel
    // wanted to the file inside Textures/ that holds it. "texture_values": pictures of one colour by file, with that
    // colour as the file stores it (3 or 4 numbers from 0 to 1). Both empty when the result has none.
    std::map<std::string, std::string> textureNames;
    std::map<std::string, std::vector<double>> textureValues;
    // Issue 248. The part models and meshes that carry no collision because they are tiny props or are walked through
    // (doors and windows), by mesh name, sorted. The performance report lists them. Empty when the result has none.
    std::vector<std::string> noCollision;
};

ExportWorkerOutput readExportResult(const Json& result, std::string_view jobId);

}
