#pragma once

#include "BuildParts.h"
#include "BuildProblem.h"
#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Columns and open walls (plan 0.4.0, issue 108, optional keys of format 10).
//
// A column stands on a floor at a point (x, y) from the floor's level up to its height (empty: the floor's
// ceiling height). Its cross section comes from the column shape registry: a shape is one file in
// core/src/columns/shapes/ with a ColumnShapeRegistrar at namespace scope, so adding one never means editing
// existing code. The built-in shapes are "round" (sort key 10), "square" (20), "tapered" (30, a round column that
// narrows toward the top) and "octagon" (40). A column may have a plinth block at its foot (base, a square block
// kColumnBlockScale times as wide as the shaft) and a capital block at its top (capital).
//
// The part maker "columns" (order 22, kind "column", group "structure") makes one part <floor>_<column>_Column for
// each column: the shaft, plinth and capital in the Exterior_Wall slot (the column's material, else the project's
// wall_outside default), with collision over the whole column. A shaft that tapers is made from faces, any other
// from a prism. The part is made by columnPart, which the pergola part maker uses for its posts.
//
// Open walls: a wall of kind Open bounds rooms and carries the slab and roof above like any wall, but is not built.
// isSolidWall is the one rule: wall solids, collision, wall material slots, cladding and the build's openings only
// take walls for which it is true, so every kind that is not a solid wall (open and curtain) is left out the same
// way. Slab and roof footprints still count the band of every wall. An opening on an open wall is left out of the
// build with the warning opening_on_open_wall (object the opening); a curtain wall builds its openings in its grid
// (CurtainWalls.h). The
// part maker "open_wall_beams" (order 23, kind "beam", group "structure") makes one part <floor>_<wall>_Beam for
// each open wall that has a beam: the wall's band from beam metres below its top up to its top, in the same slot.
//
// Problems (object the column or wall): column_inside_wall (warning: the centre lies inside the band of a solid
// wall, it is built anyway), column_unknown_shape (warning: the shape is not registered, it is left out),
// open_wall_beam_too_deep (warning: the beam is deeper than the wall is high, so it is cut to the wall's height),
// opening_on_open_wall (warning).

inline constexpr double kMinColumnWidth = 0.05;
inline constexpr double kMaxColumnWidth = 2.0;
inline constexpr double kMaxColumnHeight = 20.0;
inline constexpr double kMaxColumnBlock = 2.0;   // the most a plinth or capital block may be high
inline constexpr double kMinBeamDepth = 0.05;
inline constexpr double kMaxBeamDepth = 2.0;
inline constexpr double kColumnBlockScale = 1.3; // plinth and capital width, relative to the widest part of the shaft
inline constexpr int kMinColumnSides = 12;       // fewest sides of a round section

// A column cross section. Points are on the plan, centred on the column's own origin, running anticlockwise,
// not repeating the first point. Every t from 0 to 1 gives the same number of points, so a shaft can be lofted.
class ColumnShape {
public:
    virtual ~ColumnShape() = default;

    // Stable id stored in plan.json, for example "round". Lower case letters, digits and "_".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Round".
    virtual std::string_view name() const = 0;
    // Shapes are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // The width at the top when the column sets none: the shape's own idea of a taper.
    virtual double defaultTopWidth(double width) const { return width; }
    // The section at fraction t (0 foot, 1 top) of the height, width at the foot and topWidth at the top.
    virtual std::vector<Vec2> section(double width, double topWidth, double t) const = 0;
};

// Adds a shape to the registry. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerColumnShape(std::unique_ptr<ColumnShape> shape);

// Registers a shape while the program starts.
struct ColumnShapeRegistrar {
    explicit ColumnShapeRegistrar(std::unique_ptr<ColumnShape> shape);
};

// The shape with this id. Null when there is none.
const ColumnShape* findColumnShape(std::string_view id);

// Every registered shape, sorted by sortKey and then id.
std::vector<const ColumnShape*> allColumnShapes();

// Says what is wrong with the values of a column as a plain sentence, with path in the status when it is not empty:
// finite position, a known shape, width from kMinColumnWidth to kMaxColumnWidth, a top width in the same range,
// a height above zero up to kMaxColumnHeight, base and capital from 0 to kMaxColumnBlock and together below the
// height when it is set, a valid material name.
Status checkColumnValues(const Column& column, const std::string& path);

// The same for the kind and beam of a wall: a beam only on an open wall, from kMinBeamDepth to kMaxBeamDepth.
Status checkOpenWallValues(const Wall& wall, const std::string& path);

// checkColumnValues for a column on a floor, and a plain sentence when the column's blocks would not fit under the
// floor's ceiling height.
Status checkColumn(const Column& column, const Floor& floor);

// checkOpenWallValues, and a refusal when the beam is deeper than the wall is high.
Status checkOpenWall(const Wall& wall, const Floor& floor);

// Whether a wall is built as a wall with faces, trim, collision and openings. False for an open wall.
bool isSolidWall(const Wall& wall);

// Whether a wall builds the openings on it itself, instead of the build's opening loop cutting them: true for a
// curtain wall (its grid) and a log wall (course by course). Their openings are built uncut and never warned about as
// on an open wall.
bool wallBuildsOwnOpenings(const Wall& wall);

// Whether a floor has a wall that is built as a wall.
bool anySolidWall(const Floor& floor);

// The finished height of a column above its floor's level.
double columnHeight(const Floor& floor, const Column& column);

// The part of a column raised from world Z bottom to top, named object, with the shaft, plinth and capital, its
// collision, and no problems. Used for columns and for the posts of pergolas. Empty (no prisms and no faces) when
// the shape is not registered or top is not above bottom.
BuildPart columnPart(const Project& project, const Column& column, double bottom, double top, std::string object);

// The problems of the columns and open walls of one floor, as the build lists them.
std::vector<BuildProblem> columnProblems(const Floor& floor);

}
