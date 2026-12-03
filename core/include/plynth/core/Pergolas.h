#pragma once

#include "BuildProblem.h"
#include "Columns.h"
#include "Plan.h"
#include "Status.h"

#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Pergolas (plan 0.4.0, issue 132, optional keys of format 10).
//
// A pergola stands on a floor (or a deck's level) inside an outline on the plan, open above. Its posts come from
// the column registry (Columns.h): postShape names a shape, postWidth is the width. A beam of beamWidth by
// beamDepth runs along every edge of the outline with its underside at height above the floor's level, and posts
// stand under it: one at each corner and more along an edge so that no two posts are further apart than
// postSpacing. An edge that lies within kPergolaWallReach of the band of a solid wall gets no posts; its beam is a
// ledger fixed to the wall. Rafters of rafterWidth by rafterDepth run along direction (degrees on the plan, like a
// roof's; empty: across the longest edge, so they span the short way) at rafterSpacing or less between centres,
// on top of the beams, cut to the outline. When slatSpacing is above zero, battens as wide and as deep as a
// rafter lie across the rafters on top of them, slatSpacing apart (the gap, so the pitch is slatSpacing plus the rafter width).
//
// The part maker "pergolas" (order 42, kind "pergola", group "structure") makes one part <floor>_<pergola>_Pergola
// for each pergola: posts, beams, rafters and battens, with collision over the posts and the beams. Beams, rafters
// and battens are in the Deck slot with the pergola's material; the posts take postMaterial, else the same slot as
// the beams.
//
// covering (empty: none) is "slats", which lays the battens (slatSpacing is their gap, kDefaultSlatGap when it is 0),
// or "glass", one pane kPergolaGlassThickness thick on top of the rafters over the outline, in the Glass slot with no
// collision and no battens. With no covering, a slatSpacing above 0 still lays battens, as before.
//
// Problems (object the pergola): pergola_outline_invalid (error: fewer than three points, no area, or the outline
// crosses itself; not built), pergola_post_shape_unknown (warning: the post shape is not registered, so it has no
// posts), pergola_too_many_parts (error: it would need more than kMaxPergolaPosts posts or kMaxPergolaLines
// rafters or battens; not built).

inline constexpr double kPergolaWallReach = 0.3;   // how close an edge must lie to a wall band to be a ledger
inline constexpr double kMinPergolaHeight = 1.0;
inline constexpr double kMaxPergolaHeight = 8.0;
inline constexpr double kMinPergolaPostSpacing = 0.5;
inline constexpr double kMaxPergolaPostSpacing = 12.0;
inline constexpr double kMinBeamSize = 0.03;       // least width or depth of a beam
inline constexpr double kMaxBeamSize = 1.0;
inline constexpr double kMinRafterSize = 0.02;     // least width or depth of a rafter
inline constexpr double kMaxRafterSize = 0.5;
inline constexpr double kMinRafterSpacing = 0.1;
inline constexpr double kMaxRafterSpacing = 3.0;
inline constexpr double kMinSlatGap = 0.02;        // least gap between battens
inline constexpr double kDefaultSlatGap = 0.05;    // gap of slats when the covering is slats and no gap is set
inline constexpr std::string_view kCoveringSlats = "slats";
inline constexpr std::string_view kCoveringGlass = "glass";
inline constexpr double kPergolaGlassThickness = 0.012;
inline constexpr int kMaxPergolaPosts = 200;
inline constexpr int kMaxPergolaLines = 400;       // most rafters, and most battens

// A straight run on the plan from one point to another: the centre line of a rafter or a batten.
struct PergolaLine {
    Vec2 from;
    Vec2 to;
};

// Says what is wrong with the values of a pergola as a plain sentence, with path in the status when it is not empty.
// An outline with no points is allowed (the build reports it); one with points must be finite.
Status checkPergolaValues(const Pergola& pergola, const std::string& path);

// checkPergolaValues for a pergola given to a command: the outline needs three points that enclose some area
// without crossing, and the posts and lines must stay within kMaxPergolaPosts and kMaxPergolaLines.
Status checkPergola(const Pergola& pergola, const Floor& floor);

// The direction the rafters run, in degrees from 0 up to but not including 180: the pergola's own, else across the
// longest edge of its outline.
double pergolaDirection(const Pergola& pergola);

// For each edge of the outline (point i to point i + 1), whether it is a ledger on a wall of the floor.
std::vector<bool> pergolaWallEdges(const Floor& floor, const Pergola& pergola);

// The posts of a pergola as columns on the plan: id <pergola>_p<n>, the post shape and width, and the post
// material. Their height is set by the part. Empty when there are no free edges.
std::vector<Column> pergolaPosts(const Plan& plan, const Floor& floor, const Pergola& pergola);

// The centre lines of the rafters, cut to the outline and spread evenly from side to side; rafterSpacing is the
// most distance between centres. Empty for an outline that crosses itself or has no area.
std::vector<PergolaLine> pergolaRafters(const Pergola& pergola);

// The same for the battens, across the rafters, a batten width plus slatSpacing apart. Empty when slatSpacing is 0.
std::vector<PergolaLine> pergolaBattens(const Pergola& pergola);

// The problems of the pergolas of one floor, as the build lists them.
std::vector<BuildProblem> pergolaProblems(const Floor& floor);

}
