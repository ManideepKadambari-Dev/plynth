#pragma once

#include "BuildGeometry.h"
#include "BuildParts.h"
#include "BuildProblem.h"
#include "Plan.h"
#include "Status.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

class MaterialCatalog;

// The modern facade (issue 31, plan format 8): cladding zones on wall faces and the opening fills for sliding
// doors, fixed windows and glass walls. Louvers and fins are generator items hung on a wall
// (samples/generators/louvers.py), columns are generator items too (samples/generators/column_round.py,
// column_square.py, column_tapered.py). Core needs nothing for them beyond placing items.
//
// Cladding: the part maker "cladding" (order 10, kind "cladding", group "structure"),
// core/src/parts/makers/CladdingParts.cpp. Each zone gives one part, object <floor>_<zone>_Cladding, plynth_id the
// zone, no bevel, no collision (the wall's covers it): claddingFaces below, every face in the slot
// partSlot("Cladding", "Wall_Outside", material). The wall face under it keeps its own material. A zone that starts
// below kRoofThickness over a roof section of the floor below (roofSectionAreas) starts at kRoofThickness, on top of
// that roof, so it is not buried in the roof with its bottom in the roof's underside. Problems:
// cladding_outside_wall (warning: the zone reaches past the wall's ends or top, or lies wholly off it; it is cut
// to fit or left out).
//
// Opening fills: a registry of the kinds of fill Plynth builds when no catalog door or window is fitted. Each
// entry is a core file in core/src/fills/ naming the opening types it fits; the Blender side has the matching
// file in blender/plynth/fills/ registered under the same id. The built-in fills:
//   "sliding_door" (door): two leaves inside the inner outline in a thin frame, the leaf at the hinge jamb fixed
//       and the other on its own track on the swing side, closed. Uses the hinge and swing fields.
//   "fixed_window" (window): one pane in a slim frame, no sashes.
//   "glass_wall" (window): floor to ceiling glass in a slim frame, the opening sized by the user (usually sill 0
//       and the wall's height). Corner glass: see openingCorner.
// Large doors and shop fronts (plan 0.4.0), all closed and static, one file each in core/src/fills/:
//   "garage_door" (door): a sectional door, horizontal panels about half a metre high in a frame, the top panel
//       glazed when the door is at least 1.8 m wide.
//   "roller_shutter" (door): a roll-up door, a box at the head, guide rails, slats down to a bottom bar.
//   "bifold_door" (door): an even number of narrow glazed panels, none wider than 0.9 m, hinged together.
//   "double_door" (door): two leaves that meet in the middle, a panel below and glass above.
//   "shop_front" (window): a glazed front across the opening, a low riser, mullions at most 1.5 m apart and a
//       transom when taller than 2.4 m.
// Their Blender side is blender/plynth/fills/ under the same ids.
// An opening with no fill, or with one that is not registered or does not fit its type, gets the type's own fill
// ("door" or "window"); the build reports the second case as fill_unknown (warning). A rectangular door or
// window with a registered fill gets no automatic catalog asset (OpeningAssets.h); a frame set by the user still
// wins over the fill.
//
// Build job fields (BuildJob.h "opening"), each written only when it applies, so other jobs are as before:
//   "fill": the registered fill id, for example "sliding_door". Build it instead of the type's own fill when
//       the opening has no "asset" or the asset does not load. Left out: the type's own fill.
//   "corner": {"start": corner or null, "end": corner or null}, only for an opening of a corner glass pair.
//       corner: {"opening": "o7", "point": "p3", "u": -0.1}: the opening it meets, the corner point, and the u
//       in this opening's own box (BuildGeometry.h, u from -width / 2 at the Start jamb) of the corner point on
//       the wall's centre line, where the two panes meet. On that jamb build no frame side: run the pane and the
//       frame's top and bottom out to u (the pane in the wall's middle plane, so the two meet at the corner).
//       The cutter already reaches past the corner, so the wall's corner is gone. At sill 0 the opening of the
//       pair with the lower id has the floor over the cleared corner in its threshold; the other keeps its own.

class OpeningFill {
public:
    virtual ~OpeningFill() = default;

    // Stable id stored in plan.json and sent to Blender, for example "sliding_door".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Sliding door".
    virtual std::string_view name() const = 0;
    // Whether it fits openings of this type.
    virtual bool fits(OpeningType type) const = 0;
    // Whether two openings with this fill meeting at a corner become corner glass. Off by default.
    virtual bool cornerGlass() const { return false; }
};

// Adds a fill. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerOpeningFill(std::unique_ptr<OpeningFill> fill);

struct OpeningFillRegistrar {
    explicit OpeningFillRegistrar(std::unique_ptr<OpeningFill> fill);
};

// The fill with this id. Null when there is none.
const OpeningFill* findOpeningFill(std::string_view id);
// Every fill, sorted by id.
std::vector<const OpeningFill*> allOpeningFills();

// The fill an opening is built with: its fill when that is registered and fits its type, otherwise empty.
std::optional<std::string> openingFill(const Opening& opening);

// Checks a fill a command would set on an opening: empty, or registered (NotFound) and fitting the opening's
// type (InvalidValue).
Status checkOpeningFill(const std::optional<std::string>& fill, OpeningType type);

// Checks the values a cladding command would set on a wall of a floor: the rules of checkPlan (Plan.h), the
// material a well formed name of at most 128 characters, start below the wall's length and bottom below its
// height (InvalidValue), and no overlap with another zone of the same wall and side by more than
// kOpeningTouchTolerance both ways (InvalidValue naming it; zones that only touch are fine). zone.id is not
// checked.
Status checkCladding(const CladdingZone& zone, const Floor& floor, const Wall& wall);

// The faces of one cladding zone in world coordinates, slots empty. On the zone's wall face, along the wall
// from start to end and from bottom to top above the floor's level, standing depth out from the face: the front
// face, the rim round it and the reveals round every opening of the wall that fits it (checkOpeningFit) and
// passes through it, cut by the opening's outline (and past the corner for corner glass). No back face. A
// curved wall is followed in planar strips on the wall's own segments. Along a straight wall the zone is kept
// to the face as built: a start of 0 or an end at the wall's length reaches the face's end at a corner or a
// free end, and a zone reaching into a corner stops at the other wall's face. cut is true when the zone reaches
// past the wall's ends or top (more than 1e-6) and was cut to fit; faces is empty when nothing of it is left.
struct CladdingFaces {
    std::vector<PartFace> faces;
    bool cut = false;
};
CladdingFaces claddingFaces(const Floor& floor, const Wall& wall, const CladdingZone& zone, double elevation);

// The shortest free stretch freeCladdingZone offers, in metres.
inline constexpr double kMinFreeCladding = 0.1;

// A new cladding zone for the widest stretch along a wall face (0 to the wall's length) that no zone on that side
// covers yet, the full height of the wall, with the material given. Ties go to the stretch nearer the wall's
// start. Empty when the wall's curve is not valid or no stretch of at least kMinFreeCladding is free. The app's
// Add cladding and the CLI's cladding add without a place both use it.
std::optional<CladdingZone> freeCladdingZone(const Floor& floor, const Wall& wall, WallSide side,
                                             const std::string& material);

// The material a new cladding zone starts with: the material the wall's outside face shows now (materialAt in
// Materials.h), otherwise the first material the catalog lists. Empty when there is neither or no catalog.
std::optional<std::string> startingCladdingMaterial(const Project& project, const Wall& wall,
                                                    const MaterialCatalog* materials);

// How close sill and height of the two openings of corner glass must be, in metres.
inline constexpr double kCornerGlassTolerance = 0.005;

// Corner windows (issue 130, plan 0.4.1): an opening with corner set joins the window it meets at a corner like
// corner glass, with any Plynth fill. Its post, when the pair has one, is a square post of that width standing on the
// corner point from the sill to the head. Limits of the post width, in metres:
inline constexpr double kMinCornerPost = 0.02;
inline constexpr double kMaxCornerPost = 0.5;

// The two walls a corner window can turn at a point: exactly two walls meet there, both straight, the point is not
// rounded and they meet at 30 to 150 degrees. Sorted by id. Empty when the point is no such corner.
std::optional<std::pair<Id, Id>> cornerWindowWalls(const Floor& floor, const Id& point);

// Corner glass at one jamb of an opening. Each opening of the pair either has a fill with cornerGlass or is a window
// with corner set (a corner window, any fill), and has the rectangle shape, no frame and fits its wall
// (checkOpeningFit). A corner window does not get an automatic catalog window (OpeningAssets.h). Their walls are straight and are the only two
// walls at the corner point, which is not rounded, at an angle from 30 to 150 degrees. The jamb of each nearest
// the point is at most half the other wall's thickness plus its own wall's thickness from it along its wall's
// centre line. Sill and height match within kCornerGlassTolerance. On a wall with more than one such opening the
// nearest one counts, ties by id. OpeningCorner::reach is how far past the point the cut goes along this wall:
// to the other wall's far face, (other thickness / 2 + own thickness / 2 * |cos a|) / sin a plus kBuildCutMargin,
// with a the angle between the walls. OpeningCorner::post is the pair's corner post: the cornerPost of the one with
// the lower id when it has one, else the other's, and only when one of the two is a corner window. Empty when the jamb
// is no corner glass.
std::optional<OpeningCorner> openingCorner(const Floor& floor, const Opening& opening, HingeEnd end);

// The stretch of its wall an opening clears, in metres along the wall's centre line: its own width, and at a jamb
// with corner glass on to the wall's end and OpeningCorner::reach past it. Bands, skirting and cornices stop at both
// ends of it. from is at most to.
struct OpeningClear {
    double from = 0.0;
    double to = 0.0;
};
OpeningClear openingClearSpan(const Floor& floor, const Opening& opening);

// The opening whose corner post (cornerPost and cornerPostAsset) a pair uses at one jamb of an opening, by the rule
// above. Null when the jamb is no corner glass or the pair has no post.
const Opening* cornerPostOwner(const Floor& floor, const Opening& opening, HingeEnd end);

// The part maker "corner_posts" (order 17, kind "corner_post", group "structure") gives no part of its own: Blender
// builds the post with the fill (blender/plynth/fills/corner.py). For every pair with a post whose owner has a
// cornerPostAsset it fits that asset (PartAssets.h, role "corner_post", fit Post) into the box of the post: on the
// corner point of the walls' centre lines, from the sill to the head, the post's width both ways, turned with the
// owner's wall. The worker leaves Plynth's post out where the floor's "part_assets" has a corner_post placement for
// either opening of the pair.

// The facade problems of a floor's openings, found by core (step "check"), in the floor's opening order:
// fill_unknown (warning: the fill is not registered or does not fit the type; the type's own fill is built),
// corner_glass_mismatch (warning: two openings would be corner glass but their sills or heights differ, so the
// corner post stays; once per pair, on the opening with the lower id), corner_window_asset (warning: a corner window
// has a catalog window, so it is built as a plain window with it and the corner is not joined) and
// corner_window_alone (warning: a corner window meets no window at either corner of its wall, so it is built as a
// plain window). object is the opening.
std::vector<BuildProblem> facadeProblems(const Floor& floor);

}
