#pragma once

#include "BuildGeometry.h"
#include "Plan.h"

#include <optional>
#include <string_view>
#include <vector>

namespace plynth {

// Collision shapes (DESIGN.md sections 7.13 step 11 and 7.16), worked out in core from the same shapes the
// build makes, so the Blender side only turns each piece into a closed convex mesh named
// <object>_Collision_<NN>. Only the unreal export profile writes them, as UCX_ meshes (ExportJob.h); the plain
// profile leaves them out. Unreal needs every collision mesh to be convex, so each piece is a convex outline in
// world X and Y raised from bottom to top (a vertical prism), and what slopes is a hull: points whose convex
// hull the Blender side makes. Pieces and hulls may overlap; collision does not mind.
//
// What gets collision:
//   walls       per wall, its band at the wall's height, cut along the wall into pieces at every door and
//               plain opening; above such an opening a piece from its top (sill plus height) to the wall top,
//               below a plain opening with a sill a piece from the floor to the sill. Windows do not cut the
//               pieces, so the wall stays closed where the glass is. A curved wall gives one piece per arc
//               segment (arcSegmentCount). An end that meets another wall reaches half that wall's thickness
//               further, so corners have no gap.
//   floors      per room, every convex piece of its floor polygons, from the floor level down by the smaller
//               of kCollisionSlabThickness and the slab below (FloorBuild::slabBelow), so none hangs below the
//               ceiling of the floor below. The lowest floor has no slab below and always goes down by
//               kCollisionSlabThickness.
//   ceilings    per room, every convex piece of its ceilingPolygons, so a stair hole stays open, from the
//               ceiling up by the smaller of kCollisionSlabThickness and Floor::slabThickness, so none reaches
//               above the level of the next floor
//   thresholds  per doorway with sill 0, the convex pieces of its threshold, from the floor level down as far
//               as the floors' pieces
//   slabs       every convex piece of each of SlabBuild::polygons, from its bottom to its top
//   stairs      per stair, one piece per step, landing and column, in the order of StairBuild::steps: its
//               outline from its bottom to its top. An asset stair: a straight one gets one hull, its box's
//               front edge at its bottom and its back edge at the bottom and at the height its top step reaches;
//               the others get none here and the native build makes shapes that follow the asset's steps
//   roofs       per roof section, one hull per convex piece of each covering face: the face is cut with
//               convexPieces as seen from above, and a hull is the piece's points on the face's plane followed
//               by the same points kRoofThickness (Roofs.h) lower. For a parapet, pieces: the convex pieces of
//               each parapet face that looks up, from the lowest Z of the section's parapet faces to that
//               face's Z. Each upright face (a gable fill or glazing) gets, for each convex piece, a hull of the
//               piece's points and the same points kUprightThickness (0.1 m) inward, so a gable end can be
//               leaned on and glass is no gap.
//   door leaves and window fills get none, so doorways can be walked through
//   furniture   one box for each mesh of the item's asset, or the asset's own shapes, made by the native build, since
//               the plan does not know the asset's mesh
//   parts       BuildPart::collision and hulls, else pieces cut from the part's own shape; native/steps/CollisionRules
//               says which for every kind

inline constexpr double kCollisionSlabThickness = 0.1; // metres

// The built object a set of pieces belongs to. The names are the objects' plynth_kind custom property, and
// id is their plynth_id: the floor id for walls, thresholds, slabs and roofs, the room id for floors and
// ceilings, the stair id for stairs. A floor's roofs are told apart by plynth_roof_index (CollisionShape::index).
enum class CollisionTargetKind {
    Walls,      // "walls"
    Floor,      // "floor"
    Ceiling,    // "ceiling"
    Thresholds, // "thresholds"
    Slab,       // "slab"
    Stair,      // "stair"
    Roof,       // "roof"
    Railing,    // "railing": a stair's railings, plynth_id the stair (StairRailings.h)
    Guard,      // "guard": the guard round a stair's hole on the floor above, plynth_id the stair
};

std::string_view collisionTargetKindName(CollisionTargetKind kind);
std::optional<CollisionTargetKind> collisionTargetKindFromName(std::string_view name);

// One convex prism. outline is anticlockwise seen from above, at least 3 points, the first not repeated.
// bottom and top are world Z, top above bottom.
struct CollisionPiece {
    std::vector<Vec2> outline;
    double bottom = 0.0;
    double top = 0.0;

    bool operator==(const CollisionPiece&) const = default;
};

// The collision of one built object, in the order it is named (<object>_Collision_00, _01, ...): the pieces, then
// the hulls, numbered on from the last piece.
struct CollisionShape {
    CollisionTargetKind kind = CollisionTargetKind::Walls;
    Id id;
    std::vector<CollisionPiece> pieces;
    int index = 0;                        // RoofBuild::index for a roof; 0 otherwise
    std::vector<std::vector<Vec3>> hulls; // world points, at least 4 each and not all in one plane; roofs and ramps

    bool operator==(const CollisionShape&) const = default;
};

// The collision of one floor by the rules above, from the floor and what the build makes of it: walls first
// (one shape for the floor, pieces in wall order), then each room's floor and ceiling in room order, then the
// thresholds (one shape, in opening order), then the slab, then each stair in stair order, then each roof in
// index order. Objects with no pieces and no hulls are left out.
std::vector<CollisionShape> floorCollision(const Floor& floor, const FloorBuild& build);

// Cuts a polygon with holes into convex pieces: horizontal strips at the Y of every point (each strip piece is a
// trapezoid, so convex), then neighbours in the same column merged while the result stays convex. Each piece
// anticlockwise. Empty for an empty or degenerate polygon.
std::vector<std::vector<Vec2>> convexPieces(const WorldPolygon& polygon);

// True when the ring is convex and anticlockwise (collinear points allowed), with at least 3 points.
bool isConvexRing(const std::vector<Vec2>& ring);

}
