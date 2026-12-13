#pragma once

#include "BuildParts.h"
#include "BuildProblem.h"
#include "Geometry.h"
#include "Plan.h"
#include "Status.h"

#include <cstddef>
#include <optional>
#include <string_view>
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
//              well stays open), the stairs and ramps on those floors, the site surfaces, the skirts of the
//              ground floor's skirted decks and the outlines of its unskirted decks that reach down to the ground
//              stand; ground slot (or its material). Collision: kGroundDepth deep under it, cut into
//              convex pieces round the holes.
//   surfaces   <surface>_Surface: a prism of its outline from 0 to thickness, or one face at Z 0 when thinner than
//              0.1 mm; paving slot, ground slot for a lawn. Cut back where the ground floor's footprint stands,
//              where a later surface overlaps it, so the later one wins, round the boundary walls standing through
//              it (their gates left open) and round the ground floor's decks whose bottom is below its top. Collision from kGroundDepth under the
//              ground to its top.
//   fences     <boundary>_Fence: the boundary's line in its railing style (Railings.h) on the ground, the gates'
//              widths left open, each gate <gate>_Gate a frame and bars in the gate's width, a sliding leaf
//              beside the line on a track, shown closed, with one collision box, standing on the top of the site
//              surface under its middle; fence slot (the gate's material, else the fence's). Where boundaries meet,
//              a wall cuts every fence (which stops 5 cm clear of the wall's face) and of two walls the taller, then
//              the thicker, then the lower id cuts the other, so none stands in another; a gate leaf stops there too.
//   walls      <boundary>_Wall: a solid wall along the line thickness wide and height tall, with a wider coping on
//              top; the boundary_wall slot; gates as for fences, in the fence slot.
// The part maker "foundation" (order 60, kind "foundation", group "structure"), core/src/parts/makers/
// FoundationParts.cpp, ground floor only: when enabled, Foundation (plynth_id "foundation"): a band round the
// outside of the ground floor's footprint (not round courtyards), from the floor's level to height, standing
// stepOut out from the outer wall faces but at least 5 mm, so its faces never lie on a wall face; cut where a door
// or plain opening at sill 0 meets the ground, wider by the casing's width on each side for a door with a casing,
// so the casing reaches the ground beside the band; foundation slot. The wall faces behind it stay as they are.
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

// A boundary's line as the build and the plan view use it, in plan metres: its points without repeats (closer
// than 1e-6 m to the one before), whether it closes (a last point on the first closes it too), where each straight
// piece starts along it and how long it is, and its whole length. Piece i runs from points[i] to
// points[(i + 1) % size]. Empty points when a point is not a finite number.
struct BoundaryLine {
    std::vector<Vec2> points;
    bool closed = false;
    std::vector<double> starts;
    std::vector<double> lengths;
    double length = 0.0;
};
BoundaryLine boundaryLine(const SiteBoundary& boundary);

// The straight piece that holds the stretch from one distance to another along the line, allowing 1e-6 m, or
// empty when the stretch reaches past the line's ends or round a corner.
std::optional<std::size_t> linePieceHolding(const BoundaryLine& line, double from, double to);

// The plan point at a distance along the line. On a closed line the distance goes round as often as it needs;
// on an open one it is clamped to the ends.
Vec2 linePointAt(const BoundaryLine& line, double s);

// The plan points of the stretch from one distance to another along the line, corners included. On a closed line
// to may pass the line's length, so a stretch can run on through the first point. Empty for a stretch with no
// length.
std::vector<Vec2> lineStretch(const BoundaryLine& line, double from, double to);

// The nearest place on the line to a plan point: its distance along the line, how far the point is from it, and
// the piece it lies on with that piece's start and end distances. distance is infinite for a line with no piece.
struct LinePlace {
    double offset = 0.0;
    double distance = 0.0;
    std::size_t piece = 0;
    double pieceStart = 0.0;
    double pieceEnd = 0.0;
};
LinePlace placeOnLine(const BoundaryLine& line, Vec2 at);

// How a boundary is built along its line. gates are the gates that are built, in order along the line, each with
// its index in SiteBoundary::gates; offLine and overlapping hold the indexes of those left out (gate_off_boundary).
// stretches are the polylines the fence or wall runs along between the gates: a fence stops kGatePostRoom short
// of each gate so its end post stays outside the opening, a wall stops at the gate. A closed line without gates is
// one stretch that ends on its first point again.
inline constexpr double kGatePostRoom = 0.05; // metres
struct PlacedGate {
    std::size_t index = 0;
    double from = 0.0;
    double to = 0.0;
};
struct BoundaryLayout {
    BoundaryLine line;
    std::vector<PlacedGate> gates;
    std::vector<std::size_t> offLine;
    std::vector<std::size_t> overlapping;
    std::vector<std::vector<Vec2>> stretches;
};
BoundaryLayout boundaryLayout(const SiteBoundary& boundary);

// The build problems of one site element, as the build reports them: for a boundary its own and its gates', for a
// gate or a surface its own. Empty for an unknown id. Works the site out without the ground, so it is quick enough
// for the Properties panel.
std::vector<BuildProblem> siteProblems(const Plan& plan, std::string_view id);

}
