#pragma once

#include "../BuildJob.h"
#include "../Kit.h"
#include "../Library.h"
#include "../Project.h"
#include "../Status.h"
#include "NativeMesh.h"
#include "NativeScene.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0 (issue 335). The modular kit of an Unreal send, made natively. Core already plans the kit (Kit.h: the unique
// pieces, their names, hashes, slots and where each goes); this turns each piece into a mesh of the link bundle and puts
// the placements in the scene, with no Blender.
//
// A piece mesh is in the piece's own frame (origin at its frame's origin, Z up from the floor's level), made as the
// Blender kit made it: the prisms of its solids with the faces' generic slots S0, S1, ... in the order of
// KitPiece::slotNames, UVs in metres (side faces: u along the face from the piece's origin, v up; tops and bottoms: X and
// Y; cut faces of openings on the world plane they face), openings cut, sharp edges rounded except the edges that touch a
// cut face between two pieces, smooth normals with hard edges at 30 degrees, and the collision of the piece as closed
// convex hulls. A piece has no door, window or glass: the building sends those itself.
struct NativeKitOptions {
    double bevelWidth = 0.01;   // metres; 0 keeps every edge sharp
    int bevelSegments = 2;
    // The export's merge_parts: the wall, corner, opening, curved, floor and ceiling pieces a kit places join the shell's
    // walls, floor and ceiling meshes of their floor (one mesh each) instead of being placed, as in the Blender export. A
    // piece with a build slot that has no material in the scene keeps its placements. The kit pieces get no LODs, as in the
    // Blender export.
    bool mergeParts = false;
    bool weightedNormals = false; // the look's weighted normals; without them every face is flat
    double narrowestBevel = 0.0; // metres; above 0 an edge bevelWidth does not fit is rounded narrower, down to this
};

struct NativeKitPieceMesh {
    Status status;
    NativeMesh mesh;            // named KitPiece::mesh, hashed
    std::vector<Id> openingsNotCut; // openings the cut refused
};

// Makes the mesh of one piece.
NativeKitPieceMesh makeKitPieceMesh(const KitPiece& piece, const NativeKitOptions& options);

struct NativeKitAdded {
    Status status;
    int pieces = 0;             // piece meshes added
    int placements = 0;         // instances added
    int removedInstances = 0;   // shell instances the kit replaced
    long long triangles = 0;    // triangles of the piece meshes
    std::vector<std::string> covers; // kitCovers of the kit
    std::vector<std::string> merged; // ids of the pieces whose placements joined the shell (mergeParts), sorted
};

// Puts a kit in a scene: every piece as a mesh, every placement as an instance of kind "kit" (id the piece id, floor the
// placement's floor) with a material key for each submesh, a neutral material for each generic slot, and takes out the
// instances of the shell the kit replaces (kitCovers: "walls", "floor", "ceiling" and "stair" objects that are not
// library assets, a stair only when its id is in ModularKit::coveredStairs). Meshes no instance uses are dropped.
NativeKitAdded addKitToScene(NativeScene& scene, const ModularKit& kit, const NativeKitOptions& options);

// What an Unreal send makes a kit of: the plan of the building as built, which the export's own checks leave to the caller.
// The same rules as the Blender export's: no kit without a library and its materials, with an opening that cannot be built,
// with a door or window in a curved wall, with a ruin, or without walls; skipped says why in one sentence. The kit holds
// the wall pieces and the floor, ceiling and stair pieces (KitKinds).
struct NativeKitPlan {
    std::optional<ModularKit> kit;
    std::string skipped;
};

// The build plan planNativeKit cuts the kit from: only the stairs' assets are looked up in assets, so a stair made from a
// library asset is not cut into a piece too, while a missing or broken one is, as the build makes its steps then.
BuildPlan kitBuildPlan(const Project& project, const BuildAssetSource& assets, const BuildMaterialSource& materials);

NativeKitPlan planNativeKit(const Project& boundsSource, const std::optional<LibraryPaths>& library);

// The kit layout file text (Kit.h kitLayoutToJson) with the kit file named kitFile, for a native send: the file does not
// exist, the pieces are meshes of the link bundle ("bundle": true in the job's kit).
std::string nativeKitLayoutText(const ModularKit& kit, std::string_view projectName, std::string_view kitFile);

}
