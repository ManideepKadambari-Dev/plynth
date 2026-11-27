#pragma once

#include "BuildParts.h"
#include "Plan.h"
#include "Status.h"

#include <optional>
#include <vector>

namespace plynth {

// The site round the building and the foundation band (issues 22 and 25, plan format 8), at ground level (Z 0,
// the ground floor's level).
//
// The part maker "site" (order 70, kinds "site" and "gate", group "surfaces"; owner answer Q8), site call only,
// core/src/parts/makers/SiteParts.cpp:
//   ground     Site_Ground (plynth_id "ground"): one face at Z 0 over the bounds of everything built plus margin,
//              with holes where the ground floor's footprint (grown by the foundation band when it is on), the
//              outline of every floor below ground with its courtyards (so a basement shows its cut and a light
//              well stays open), the stairs and ramps on those floors, the site surfaces and the skirts of the
//              ground floor's decks stand; ground slot (or its material). Collision: kGroundDepth deep under it, cut into
//              convex pieces round the holes.
//   surfaces   <surface>_Surface: a prism of its outline from 0 to thickness, or one face at Z 0 when thinner than
//              0.1 mm; paving slot, ground slot for a lawn. Cut back where the ground floor's footprint stands, and
//              where a later surface overlaps it, so the later one wins. Collision from kGroundDepth under the
//              ground to its top.
//   fences     <boundary>_Fence: the boundary's line in its railing style (Railings.h) on the ground, the gates'
//              widths left open, each gate <gate>_Gate a frame and bars in the gate's width, a sliding leaf
//              beside the line on a track, shown closed, with one collision box; fence slot (the gate's material,
//              else the fence's).
//   walls      <boundary>_Wall: a solid wall along the line thickness wide and height tall, with a wider coping on
//              top; the boundary_wall slot; gates as for fences, in the fence slot.
// The part maker "foundation" (order 60, kind "foundation", group "structure"), core/src/parts/makers/
// FoundationParts.cpp, ground floor only: when enabled, Foundation (plynth_id "foundation"): a band round the
// outside of the ground floor's footprint (not round courtyards), from the floor's level to height, standing
// stepOut out from the outer wall faces but at least 5 mm, so its faces never lie on a wall face; cut where a door
// or plain opening at sill 0 meets the ground; foundation slot. The wall faces behind it stay as they are.
// Problems: site_outline_invalid (error: that surface or boundary is not built: an outline that crosses itself,
// a surface wholly under the building or later surfaces, a line with no length), gate_off_boundary (error: that
// gate is left out: it is not on one straight piece of its line, or it overlaps another gate),
// site_overlaps_building (warning: a surface reaches under the ground floor's footprint, or a boundary crosses it
// by more than 5 cm), railing_style_unknown (warning: the fence is built with posts_rails).

inline constexpr double kGroundDepth = 0.2; // metres of collision under the ground

// Checks the values a site command would set, with the rules of checkPlan, and more for boundaries: each piece
// of the line at least kMinRailingSegment long and the whole line at most kMaxRailingLength (Railings.h), a fence's
// style registered and its height within the style's range, and every gate wholly on one straight piece of the
// line without overlapping another gate. InvalidValue with a plain sentence.
Status checkSiteBoundary(const SiteBoundary& boundary);
Status checkSiteSurface(const SiteSurface& surface);
Status checkSiteGround(const SiteGround& ground);
Status checkFoundation(const Foundation& foundation);

// The length of a boundary's line, for placing gates by offset.
double boundaryLength(const SiteBoundary& boundary);

}
