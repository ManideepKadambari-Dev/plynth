#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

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
// withBayWindows returns a copy of the project in which every bay window has a plain opening <bay>_o on its host
// wall on each floor of its range, with autoFrame off, so the wall is cut where the bay opens. Without bay windows
// it is an unchanged copy. The part maker "bay_windows" (order 18, kind "bay_window", group "structure") makes one
// part <floor>_<bay>_Bay. The bay role takes a library asset (PartAssets.h, fit Box over the whole bay).

inline constexpr double kMinBayWidth = 0.6; // metres
inline constexpr double kMaxBayWidth = 8.0;
inline constexpr double kMinBayProjection = 0.2;
inline constexpr double kMaxBayProjection = 3.0;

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

// Checks the values of a bay window as plain sentences, with where starting at path (empty: no where). These are the
// rules of plan.json: finite numbers in the ranges above, names well formed, angle from 5 to 85 degrees.
Status checkBayWindowValues(const BayWindow& bay, const std::string& path);

// The same, and also that the wall is a wall of the floor and the bay fits along it. Commands use this one.
Status checkBayWindow(const BayWindow& bay, const Plan& plan, const Floor& floor);

// The project to build, as described above.
Project withBayWindows(const Project& project);

}
