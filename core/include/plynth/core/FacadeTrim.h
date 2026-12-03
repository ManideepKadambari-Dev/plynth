#pragma once

#include "BuildGeometry.h"
#include "BuildParts.h"
#include "BuildProblem.h"
#include "Plan.h"
#include "Status.h"
#include "Trim.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Bands, cornices and opening surrounds (issues 128 and 129, optional keys of plan format 10).
//
// Bands: the part maker "bands" (order 14, kind "band", group "structure"), core/src/parts/makers/BandParts.cpp.
// A FacadeBand is a moulding swept along the outside faces of the solid walls of its floor: the faces that look
// into no room, of the walls it lists (every wall when it lists none). The profile is a trim profile
// (TrimProfiles.h) of profileHeight by profileDepth; "square" is the plain rectangle, "bevel" the chamfer, and
// "string_course" and "cornice" are the classic mouldings of this file's profiles. A Band sits with its bottom at
// height above the floor's level (half the ceiling height when it has none); a Cornice with its top at the top of
// the wall (its bottom at height when that is set). The path is the outside face of the wall solids, so corners
// are mitred, curved walls follow their segments and rounded corners follow their arcs. It is broken where an
// opening crosses the band's height (wider by the width of the opening's surround when it has one) and where the
// wall is lower than the top of the band. One part for each band, object <floor>_<band>_Band or _Cornice, plynth_id
// the band, slot Band or Cornice in the Wall_Outside look (the band's material, else the project's wall default),
// no bevel, no collision (the wall's covers it). Problems (object the band, all warnings):
// band_wall_missing (a listed wall is gone: the band skips it, or is left out when none is left),
// band_no_face (nothing of the band stands on this floor: no solid wall is tall enough, or every face is cut away),
// band_profile_missing (the profile is not registered, so the square one is used).
//
// Surrounds: the part maker "surrounds" (order 16, kind "surround", group "structure"),
// core/src/parts/makers/SurroundParts.cpp. An opening with a surround gets one part <floor>_<opening>_Surround,
// plynth_id the opening: a frame of width (across the wall face, away from the opening) and depth (out from the face)
// swept round the opening's outline on one face. With no profile the section is a plain box. With bottom false the
// bottom edge is left off. Frames of neighbouring openings, also on other floors, may touch. Problem
// surround_profile_missing (warning, object the opening).

inline constexpr double kMinBandProfileHeight = 0.02;
inline constexpr double kMaxBandProfileHeight = 2.0;
inline constexpr double kMinBandProfileDepth = 0.01;
inline constexpr double kMaxBandProfileDepth = 1.5;
inline constexpr double kMaxBandHeight = 100.0;
inline constexpr double kMinSurroundDepth = 0.01;
inline constexpr double kMaxSurroundDepth = 2.0;
inline constexpr double kMinSurroundWidth = 0.02;
inline constexpr double kMaxSurroundWidth = 2.0;
inline constexpr double kMinFrameDepth = 0.01;
inline constexpr double kMaxFrameDepth = 3.0;
inline constexpr double kMinFrameThickness = 0.02;
inline constexpr double kMaxFrameThickness = 2.0;
// A frame or surround standing out further than this from the wall face gets collision of its own, in metres.
inline constexpr double kMinFrameCollisionDepth = 0.05;

// How far a band or frame is sunk into the wall face so no gap shows, in metres.
inline constexpr double kTrimEmbed = 0.01;

// Says what is wrong with the values of a band as a plain sentence, with path in the status when it is not empty.
// Checks the profile and material names, profileHeight 0.02 to 2, profileDepth 0.01 to 1.5 and height 0 to 100.
Status checkBandValues(const FacadeBand& band, const std::string& path);

// The same, and that every wall the band lists is a wall of the floor (NotFound).
Status checkBand(const FacadeBand& band, const Floor& floor);

// The same for the surround of an opening: depth 0.01 to 2, width 0.02 to 2, the profile and material names.
Status checkSurroundValues(const OpeningSurround& surround, const std::string& path);

// Projecting frames (plan-level, Plan.h FacadeFrame): the part maker "frames" (order 15, kind "frame", group
// "structure"), core/src/parts/makers/FrameParts.cpp, called for the site. Each frame gives one part <frame>_Frame, plynth_id
// the frame: a box on the face of its wall, as wide as its span and as tall as the floors it covers, with the middle
// left open: two sides, and a top and a bottom when they are on. It starts at the level of fromFloor and ends at
// the top of the slab of toFloor. Every face is in the slot Frame in the Wall_Outside look. Collision: one box
// for each piece when depth is above kMinFrameCollisionDepth. An opening surround that stands out further than
// that gets a convex hull for each stretch of its sweep. Problems (object the frame, warnings):
// frame_floor_missing (a floor is not in the plan or the range is the wrong way round: left out),
// frame_wall_missing (the wall is not on fromFloor: left out),
// frame_outside_wall (the span reaches past the wall and is cut to fit, or nothing is left and it is left out).

// Says what is wrong with the values of a frame as a plain sentence, with path in the status when it is not empty.
// Checks the span (start at least 0, end past start), depth 0.01 to 3, thickness 0.02 to 2 and the material name.
Status checkFrameValues(const FacadeFrame& frame, const std::string& path);

// The same, and that both floors are in the plan in the right order and the wall is a wall of fromFloor
// (NotFound or InvalidValue).
Status checkFrame(const Plan& plan, const FacadeFrame& frame);

// What frameBuild found. code is empty when the frame is built.
struct FrameBuild {
    std::vector<PartPrism> prisms;           // slots are left empty
    std::vector<CollisionPiece> collision;   // empty when the frame is shallow
    std::string code;                        // the problem code, or empty
    std::string message;
    bool cut = false;                        // the span was cut to the wall
    Vec2 outward{0.0, 0.0};                  // world X and Y out from the face it stands on, at the span's middle
};

// Works out the boxes of a frame. floors are the plan's floor builds in plan order, for the rooms, and levels the
// floor elevations.
FrameBuild frameBuild(const Plan& plan, const std::vector<FloorBuild>& floors, const std::vector<double>& levels,
                      const FacadeFrame& frame);

// What bandBuild found.
struct BandBuild {
    std::vector<Sweep> sweeps;       // in world coordinates
    std::vector<Id> missingWalls;    // listed walls that are not on the floor
    bool profileMissing = false;     // the square profile was used instead of the band's
};

// Works out the sweeps of a band on a floor from the floor's build (its wall solids).
BandBuild bandBuild(const Floor& floor, const FloorBuild& build, const FacadeBand& band);

// What surroundBuild found.
struct SurroundBuild {
    std::vector<Sweep> sweeps;       // in world coordinates
    std::vector<std::vector<Vec3>> hulls; // collision, empty when the frame is shallow
    WallSide side = WallSide::Right; // the face the frame stands on
    bool profileMissing = false;
};

// Works out the frame of an opening with a surround. Empty when the opening has none or its outline is not there.
std::optional<SurroundBuild> surroundBuild(const Floor& floor, const FloorBuild& build, const OpeningBuild& built,
                                           const Opening& opening);

}
