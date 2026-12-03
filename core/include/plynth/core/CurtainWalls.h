#pragma once

#include "BuildParts.h"
#include "Plan.h"
#include "Status.h"

#include <string>
#include <utility>
#include <vector>

namespace plynth {

// Curtain walls (issue 112, plan 0.4.1). A wall of kind Curtain (WallKind in Plan.h) is a glass grid with mullions
// instead of a solid: isSolidWall is false for it, so wall solids, collision, cladding and trim leave it out, while
// it still bounds rooms and carries the slab and roof above like any wall. Its grid is Wall::curtain (CurtainGrid).
// The part maker "curtain_walls" (order 12, kind "curtain_wall", group "structure") makes one part
// <floor>_<wall>_Curtain: mullions and transoms as prisms, glass faces in the Glass slot, following a curved wall
// by segments. A door or window opening on a curtain wall breaks the grid round it.
// The mullion and the panel roles take a library asset (PartAssets.h): mullion fits Run along each mullion and
// transom, panel fits Panel in each grid cell. With no asset set, or when it cannot fit, Plynth's grid is built.

inline constexpr double kMinMullionSpacing = 0.3;  // metres
inline constexpr double kMaxMullionSpacing = 6.0;
inline constexpr double kMinMullionWidth = 0.01;
inline constexpr double kMaxMullionWidth = 0.5;
inline constexpr double kMinMullionDepth = 0.02;
inline constexpr double kMaxMullionDepth = 1.0;

// Checks the values of a curtain grid as plain sentences, with where starting at path (empty: no where).
Status checkCurtainGrid(const CurtainGrid& grid, const std::string& path);

// One cell of the grid: u along the wall and v up from its foot, in metres.
struct CurtainCell {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;

    bool operator==(const CurtainCell&) const = default;
};

// Where the grid lines and the cells of a curtain wall are.
struct CurtainLayout {
    std::vector<double> mullions; // u of each mullion centre, including both ends
    std::vector<double> transoms; // v of each transom centre, including the foot and the head
    std::vector<CurtainCell> cells;

    bool operator==(const CurtainLayout&) const = default;
};

// The grid of a wall of this length and height. breaks are the spans (u from, u to) of the openings on the wall,
// which the grid leaves out.
CurtainLayout curtainLayout(const CurtainGrid& grid, double length, double height,
                            const std::vector<std::pair<double, double>>& breaks);

}
