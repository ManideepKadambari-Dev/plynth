#pragma once

#include "BuildParts.h"
#include "Plan.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Curtain walls (issue 112, plan 0.4.1). A wall of kind Curtain (WallKind in Plan.h) is a glass grid with mullions
// instead of a solid: isSolidWall is false for it, so wall solids, collision, cladding and trim leave it out, while
// it still bounds rooms and carries the slab and roof above like any wall. Its grid is Wall::curtain (CurtainGrid);
// an empty grid uses the defaults of CurtainGrid. A grid on a wall that is not a curtain wall is refused.
//
// The part maker "curtain_walls" (order 12, kind "curtain_wall", group "structure") makes one part
// <floor>_<wall>_Curtain for each curtain wall: a sill and a head across the wall's band at its foot and top, the
// mullions and transoms as prisms mullionDepth deep, glass panes in the Glass slot, and a spandrel panel over the
// slab edge on the face that looks into no room, from the slab's bottom to its top. Frame, sill, head and spandrel
// use the Frame slot with frameMaterial. A curved wall is followed by its segments. Collision covers each bay from
// the foot to the top, leaving doorways open.
//
// A door or window opening on a curtain wall breaks the grid round it: mullions stand at its jambs, a bar runs
// under a window and over the opening, and no grid line crosses it. The opening is built like any other (its fill
// or catalog asset), but nothing is cut from a wall solid (OpeningBuild::uncut), it gets no casing or sill trim,
// and a door's threshold carries the floor through the sill. opening_on_open_wall is not given for curtain walls.
//
// The mullion and the panel roles take a library asset (PartAssets.h): mullion fits Run in the box of each mullion
// (an asset modelled as an upright bar), panel fits Panel in each glass cell. With no asset set, or when it cannot
// fit, Plynth's mullions or glass are built. The sill, head, transoms and spandrels stay Plynth's.

inline constexpr double kMinMullionSpacing = 0.3;  // metres
inline constexpr double kMaxMullionSpacing = 6.0;
inline constexpr double kMinTransomSpacing = 0.3;  // 0 also allowed: no transoms
inline constexpr double kMaxTransomSpacing = 6.0;
inline constexpr double kMinMullionWidth = 0.01;
inline constexpr double kMaxMullionWidth = 0.5;
inline constexpr double kMinMullionDepth = 0.02;
inline constexpr double kMaxMullionDepth = 1.0;
inline constexpr double kCurtainGlassThickness = 0.012;
inline constexpr double kSpandrelThickness = 0.03;

// Checks the values of a curtain grid as plain sentences, with where starting at path (empty: no where): spacings,
// width and depth in the ranges above, the mullions narrower than half their spacing, materials well formed names.
Status checkCurtainGrid(const CurtainGrid& grid, const std::string& path);

// The grid a curtain wall uses: its own, or the defaults.
CurtainGrid curtainGridOf(const Wall& wall);

// One opening on a curtain wall as the grid sees it: u along the wall from u0 to u1, v up from the wall's foot from
// v0 to v1, in metres.
struct CurtainBreak {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;

    bool operator==(const CurtainBreak&) const = default;
};

// One clear glass cell: u along the wall and v up from its foot, in metres, between the faces of the mullions and
// bars round it.
struct CurtainCell {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;

    bool operator==(const CurtainCell&) const = default;
};

// One horizontal bar of the grid in one bay: from the face of the mullion at u0 to the face of the one at u1,
// centred at v.
struct CurtainBar {
    double u0 = 0.0;
    double u1 = 0.0;
    double v = 0.0;

    bool operator==(const CurtainBar&) const = default;
};

// Where the grid lines and the cells of a curtain wall are. The sill fills v from 0 to the mullion width and the
// head from the height less the mullion width to the height; mullions stand between them. End mullions sit inside
// the wall's ends, the others are spread evenly at about mullionSpacing, transoms at about transomSpacing. Every
// break gets a mullion at each jamb, a bar under it when it has room above the sill and a bar over it when it has
// room below the head; grid mullions and transoms that would touch a break are left out.
struct CurtainLayout {
    std::vector<double> mullions;     // u of each mullion centre, in order
    std::vector<CurtainBar> transoms; // every bar between two mullions, sill and head not included
    std::vector<CurtainCell> cells;   // every glass cell, bay by bay from the start, bottom to top

    bool operator==(const CurtainLayout&) const = default;
};

// The grid of a wall of this length and height, with breaks for the openings on it. Empty when the wall is too
// short or low for its mullions.
CurtainLayout curtainLayout(const CurtainGrid& grid, double length, double height, const std::vector<CurtainBreak>& breaks);

// The breaks of the openings on a curtain wall of a floor, in the floor's opening order.
std::vector<CurtainBreak> curtainBreaks(const Floor& floor, const Wall& wall);

}
