#pragma once

#include "Geometry.h"
#include "OpeningAssets.h"
#include "Plan.h"
#include "Stairs.h"

#include <string_view>
#include <vector>

namespace plynth {

// A catalog asset built in place of a stair type's steps (Plan.h, Stair::asset, plan format 9). The stair's type
// stays and says what kind of stair the asset is: straight, l_shape, u_shape or spiral. A ramp takes no asset.
//
// Conventions for stair assets, as for every asset: the pivot is the bottom centre of its box, x along its width,
// y along its depth with the front at -y, z up. The bottom step is at the front and the stair climbs toward the
// back. A straight or spiral asset leaves at its back, an l_shape on its turn side near the back, a u_shape at its
// front on its turn side. Stair::turn says which way the asset turns or winds; the asset is never mirrored. An
// asset modelled another way is turned once in the catalog (assets orient).
//
// Place, in the stair's own frame (Stairs.h: u to the right of the climb, v along it, (0, 0) at the stair's x
// and y): the middle of the asset's front edge at (0, 0) and its back toward the climb, so asset (x, y) is
// (u, v - D / 2) with W = size.width and D = size.depth. Plan size is kept; only z is scaled, by
// stairAssetScaleZ, so the top step meets the floor above.
//
// Layout (stairLayout for an asset stair): steps empty; rise, riserCount and riser as for the type; footprint the
// asset's box on the plan, u from -W / 2 to W / 2 and v from 0 to D, positive signedArea, with one extra point
// on a straight edge where the guard's gap must end. That footprint is the hole: the slab's well sides, the room
// floors above, the guard and the upper floor's locked outline all follow it, so a swap moves them. The whole box
// is cut, which gives full headroom along the climb. With s = 1 for a right turn and -1 for a left one:
//   straight, spiral  walkLine (0, 0), (0, D); no extra point
//   l_shape           walkLine (-s W / 4, 0), (-s W / 4, 3 D / 4), (s W / 2, 3 D / 4); extra point (s W / 2, D / 2)
//   u_shape           walkLine (-s W / 4, 0), (-s W / 4, 3 D / 4), (s W / 4, 3 D / 4), (s W / 4, 0); extra point
//                     (0, 0)
// arrival is the walk line's last point, so the guard (StairRailings.h) leaves open the edge piece it lies on.
// Problems (Stairs.h): stair_asset_stretched (warning) when stairAssetStretch is above kMaxStairAssetStretch.

inline constexpr double kMaxStairAssetStretch = 0.1;
inline constexpr std::string_view kStairCategory = "stair";

// Says whether a stair is built from a catalog asset.
bool isAssetStair(const Stair& stair);

// The footprint and walk line of an asset stair in the stair's own frame (u, v), by the table above. Empty when
// the stair has no asset.
struct StairAssetFrame {
    std::vector<Vec2> footprint;
    std::vector<Vec2> walkLine;

    bool operator==(const StairAssetFrame&) const = default;
};

StairAssetFrame stairAssetFrame(const Stair& stair);

// How much the asset must be stretched up to climb rise: |rise / top - 1|, so 0.1 is 10 percent. 0 without an
// asset.
double stairAssetStretch(const Stair& stair, double rise);

// The scale on z the asset gets: rise / top, kept from 1 - kMaxStairAssetStretch to 1 + kMaxStairAssetStretch.
// Beyond that the top step stops short of the floor above or rises past it, and the stair gets
// stair_asset_stretched naming by how much. 1 without an asset.
double stairAssetScaleZ(const Stair& stair, double rise);

// Where the asset goes in the world for a layout whose status is ok, at the lower floor's level: the pivot at plan
// (x, y) moved D / 2 along the climb, at world (x, -y, elevation); rotationZ as itemPlacement gives for an item
// turned (rotation + 180) mod 360, so its front faces back down the climb; scale (1, 1, stairAssetScaleZ).
OpeningAssetBuild stairAssetBuild(const Stair& stair, const StairLayout& layout, double elevation);

}
