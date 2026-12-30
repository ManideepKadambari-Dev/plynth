#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Bay windows (issue 131, plan 0.4.1; Floor::bayWindows, "bay_windows" in plan.json, written only when there are some).
// A bay window stands out from a wall: low walls to the sill, mullions, glass and frames, a seat board, a bay floor
// joined to the room floor, a roof built by its roof type over the bay outline, and a soffit for an oriel (base
// above 0). It runs through the floors from its own up to toFloor.
//
// The shape is a registry entry (BayShape): one file each in core/src/bays/shapes/ with a BayShapeRegistrar at
// namespace scope. The built-in shapes are "canted" (sort key 10, angled side panes), "box" (20) and "bow" (30, an
// arc of panes).
//
// A bay stands on a straight wall. Its storeys are its own floor and every floor above it up to toFloor; on a floor
// above its own the host is the straight wall in line with the bay's wall (bayWindowStoreys). The bay's own frame:
// x along the wall from the bay's centre, y out from the wall's outside face on the bay's side, both in metres.
//
// withBayWindows returns a copy of the project in which every bay window has a plain opening on its host wall on each
// storey (bayWindowOpeningId), with autoFrame off, so the wall is cut where the bay opens. The opening is the bay's
// width less kBayPostWidth at each end. It starts at the bay floor (base on the bay's own floor, 0 above) and ends at
// the head of that storey's glass, kept to the wall's height. A storey whose opening does not fit its wall, and every
// storey above it, gets none. Without bay windows it is an unchanged copy.
//
// The part maker "bay_windows" (order 18, kind "bay_window", group "structure") makes one part <floor>_<bay>_Bay on
// the bay's own floor for every storey that has its opening: the bay floor (kBaySlabThickness, its underside the
// Soffit slot, so an oriel shows a soffit), a floor at each higher storey, low walls of kBayWallThickness along the
// outline below each storey's glass and between storeys, a header of kBayHeaderHeight above the top glass, mullions
// at every point of the outline, head and sill rails and glass on every pane, a seat board at the sill of each storey
// whose sill is at least kMinBaySeatSill, and a roof of the bay's roof type over the outline grown by kBayRoofOverhang,
// leaning on the wall (the roof of the outline mirrored behind the wall face, cut at that face). Walls and the floor
// edge in the bay's material (wall outside surface), the roof covering in its roof material (roof surface, flat roof
// surface for "flat"), frames, mullions and rails in its frame material, the glass and the seat board in the
// project's glass and trim surfaces. Collision: one piece over the outline from the bay floor to the roof's base; the
// native build takes the part's own floor, walls and panes instead, so the bay can be stepped into.
// The bay role takes a library asset (PartAssets.h, fit Box over the whole bay: width along the wall, depth out from
// it with the front away from the wall, height from the bay floor's underside to the top of the roof); when it fits
// the Plynth part is left out. Problems (warnings, object the bay): bay_window_wall_missing (the wall is gone or
// curved, the bay is left out), bay_window_no_room (no opening fits on its own floor, the bay is left out),
// bay_window_cut (it stops below toFloor, at the first storey with no wall in line or no room for the opening, or
// toFloor is not a floor above), bay_window_shape_unknown (the canted shape is built), bay_window_roof_unknown (a flat
// top is built).

inline constexpr double kMinBayWidth = 0.6; // metres
inline constexpr double kMaxBayWidth = 8.0;
inline constexpr double kMinBayProjection = 0.2;
inline constexpr double kMaxBayProjection = 3.0;
inline constexpr double kMinBayAngle = 5.0;  // degrees
inline constexpr double kMaxBayAngle = 85.0;
inline constexpr double kMaxBayBase = 10.0;  // metres
inline constexpr double kMaxBaySill = 3.0;
inline constexpr double kMinBayHeight = 0.3;
inline constexpr double kMaxBayHeight = 6.0;
inline constexpr double kMinBayPane = 0.15;          // the shortest side of the outline
inline constexpr double kBayWallThickness = 0.12;
inline constexpr double kBayPostWidth = 0.1;         // the mullion at each end, against the wall
inline constexpr double kBayMullionWidth = 0.08;
inline constexpr double kBaySlabThickness = 0.2;
inline constexpr double kBayHeaderHeight = 0.25;
inline constexpr double kBayRoofOverhang = 0.1;
inline constexpr double kMinBaySeatSill = 0.25;
inline constexpr int kBowPanes = 5;

// A bay shape. The outline is the open line of the glass in the bay's own frame: x along the wall from -width / 2 to
// width / 2, y out from the wall face. The first and the last point are on the wall face.
class BayShape {
public:
    virtual ~BayShape() = default;

    // Stable lower case id stored in plan.json, for example "canted".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Canted".
    virtual std::string_view name() const = 0;
    // Shapes are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // Whether the shape uses BayWindow::angle; the app and the CLI offer it only then.
    virtual bool usesAngle() const { return false; }
    virtual std::vector<Vec2> outline(const BayWindow& bay) const = 0;
};

// Adds a shape. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerBayShape(std::unique_ptr<BayShape> shape);

// Registers a shape while the program starts.
struct BayShapeRegistrar {
    explicit BayShapeRegistrar(std::unique_ptr<BayShape> shape);
};

// The shape with this id. Null when there is none.
const BayShape* findBayShape(std::string_view id);

// Every registered shape, sorted by sortKey and then id.
std::vector<const BayShape*> allBayShapes();

// The outline of a bay by its shape, or by the canted shape when its shape is not registered. Empty when neither is.
std::vector<Vec2> bayWindowOutline(const BayWindow& bay);

// Checks the values of a bay window as plain sentences, with where starting at path (empty: no where). These are the
// rules of plan.json: finite numbers in the ranges above, the offset 0 or more, the roof pitch from 0 to 75 degrees,
// names well formed.
Status checkBayWindowValues(const BayWindow& bay, const std::string& path);

// The same, and also: the shape and the roof type are registered, the wall is a straight wall of the floor, the bay
// fits along its free part (Openings.h wallSpan), its glass head is not above the wall's top, every side of its
// outline is at least kMinBayPane long and the outline runs left to right within the bay's width in front of the wall, toFloor
// is this floor or one above it, and its opening fits the wall on its own floor. Commands use this one.
Status checkBayWindow(const BayWindow& bay, const Plan& plan, const Floor& floor);

// A new bay window with the defaults, centred on a wall. Used by the app and the CLI.
BayWindow defaultBayWindow(const Id& wall, double offset);

// One storey of a bay window: the floor, the wall in line with the bay's wall on it, the bay's centre along that wall
// and the side of that wall the bay stands on.
struct BayStorey {
    std::size_t floorIndex = 0;
    Id wall;
    double offset = 0.0;
    WallSide side = WallSide::Right;
};

// The storeys of a bay on floor floorIndex: its own first, then each floor above up to toFloor while a straight wall
// in line with the bay's wall runs under the whole bay there. cut is true when it stops below toFloor or toFloor is not
// its floor or one above it. Empty when the bay's own wall is gone or curved.
struct BayStoreys {
    std::vector<BayStorey> storeys;
    bool cut = false;
};
BayStoreys bayWindowStoreys(const Plan& plan, std::size_t floorIndex, const BayWindow& bay);

// The id of the opening withBayWindows cuts on storey k (0 is the bay's own floor): <bay>_o, then <bay>_o2, <bay>_o3.
Id bayWindowOpeningId(const BayWindow& bay, std::size_t storey);

// The opening withBayWindows cuts on storey k (0 is the bay's own floor), without its id check.
Opening bayWindowOpening(const BayWindow& bay, const BayStorey& storey, std::size_t k, double wallHeight);

// The project to build, as described above.
Project withBayWindows(const Project& project);

}
