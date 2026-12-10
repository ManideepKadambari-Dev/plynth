#pragma once

#include "BuildParts.h"
#include "BuildProblem.h"
#include "Geometry.h"
#include "Plan.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Shell buildings (issue 141, plan format 15): one curved closed solid that is wall and roof together, standing on an
// outline, for igloos, dome houses, tipis and geodesic domes. A plan holds them in Floor::shells.
//
// Shell types are registry entries. A built-in type is one file in core/src/shells/types/ with a ShellTypeRegistrar at
// namespace scope, and one Blender file in blender/plynth/building/shell_types/ with the same id that makes its solid
// (plain mesh code), so adding a type never means editing existing code. The three built in:
// - dome (10): a half ellipse turned round the centre, steep at the foot and flat at the top.
// - cone (20): a straight slope from the foot to a point at the top, a tipi.
// - geodesic (30): a half sphere of flat triangles, a geodesic dome.
//
// How a shell is shaped. Its centre is the area centre of the outline, which must go once round it (every point of the
// outline is seen from the centre, checked by checkShellBuild). The surface is the type's profile turned to the outline:
// at the fraction t of the way from the centre to the outline in a direction, its height is rise * profile(t) above the
// floor's level, and it is thickness thick (measured across the surface, the foot cut flat on the floor's level). An
// opening is on the ray from the centre at its angle (0 toward plan +x, growing toward plan +y), cut straight through
// as a prism of its shape (OpeningShapes.h) width wide and height high from sill above the floor's level, with the
// sides of the cut in the frame slot and, for a window, a pane of glass in the middle of the shell. A door is an open
// doorway with a frame. Under the shell there is a floor slab of the foot's shape, 0.15 m thick, its top at the floor's
// level. The shell is the building shell and has no asset swap; the parts of it a person fits (doors, windows) are
// the openings' own business (a fill asset on an opening is not used on a shell).
//
// The Blender worker reads the shell from the "shell" key of a build part (BuildParts.h) of kind "shell". Core only
// works out what is asked for and what is wrong; the surface itself is made in Blender, and the 3D view, the export
// and the Unreal assembly take the mesh from there like any other part. The kit (Kit.h) does not hold shells: each is
// one unique mesh. Collision is made by the worker as convex hulls that leave the doorways open.
//
// Problems (all step "check", object the shell id or the opening id):
//   shell_type_unknown        (error)   the type is not registered; the shell is left out
//   shell_outline_not_round   (error)   the outline does not go once round its centre; left out
//   shell_too_thick           (error)   the thickness is half the rise or the smallest radius or more; left out
//   shell_opening_shape       (warning) the opening's shape is unknown or does not fit its size; the opening is left out
//   shell_opening_too_wide    (warning) the opening is as wide as the shell; left out
//   shell_opening_too_high    (warning) the top of the opening is above the surface where it is cut; left out
//   shell_openings_overlap    (warning) two openings overlap; the later one is left out

inline constexpr std::string_view kShellFloorKind = "shell_floor";
inline constexpr std::string_view kShellKind = "shell";
// The thickness of the floor slab under a shell, in metres.
inline constexpr double kShellFloorThickness = 0.15;

class ShellType {
public:
    virtual ~ShellType() = default;

    // Stable id stored in plan.json, for example "dome". Lower case letters, digits and "_".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Dome".
    virtual std::string_view name() const = 0;
    // One plain sentence for the app and the CLI.
    virtual std::string_view description() const = 0;
    // Types are listed by this key, then by id. Built-in types use 10, 20 and so on.
    virtual int sortKey() const = 0;
    // The height of the outer surface as a fraction of the rise at the fraction t of the way from the centre (0) to the
    // outline (1): 1 at t = 0 and 0 at t = 1. The same formula is in the Blender file of the type.
    virtual double profile(double t) const = 0;
};

// Adds a type. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerShellType(std::unique_ptr<ShellType> type);

// Registers a type while the program starts.
struct ShellTypeRegistrar {
    explicit ShellTypeRegistrar(std::unique_ptr<ShellType> type);
};

// The type with this id. Null when there is none.
const ShellType* findShellType(std::string_view id);

// Every registered type, sorted by sortKey and then id.
std::vector<const ShellType*> allShellTypes();

// The ids of every registered type joined with ", ", for messages.
std::string shellTypeList();

// The centre of a shell: the area centre of its outline, in the plan's own x and y. A ring of no area gives its first
// point.
Vec2 shellCentre(const std::vector<Vec2>& outline);

// How far the outline is from a centre along a direction (radians, plan x toward plan y). 0 when the ray does not meet
// the outline.
double shellRadius(const std::vector<Vec2>& outline, Vec2 centre, double angle);

// Says whether the outline goes once round the centre in one turning direction (checked by the angle of its points).
bool shellOutlineIsRound(const std::vector<Vec2>& outline, Vec2 centre);

// What is wrong with a shell: whether it can be built at all, which openings are left out, and the problems for both.
struct ShellCheck {
    bool usable = true;
    std::set<Id> leftOut;
    std::vector<BuildProblem> problems;
};

// Works out a shell's problems (see the list above). Does not look at the project's other objects.
ShellCheck checkShellBuild(const Shell& shell, const Id& floor);

// The shell as the worker reads it, in world coordinates: outline anticlockwise, openings checked (those in
// check.leftOut are not in it), the slots empty. level is the floor's level. Null when check.usable is false.
std::optional<PartShell> shellBuild(const Shell& shell, const ShellCheck& check, double level);

}
