#pragma once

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

// Awnings (plan 0.4.0, optional keys of format 10): a cover standing out from a wall face over a shop front or a
// door. Each awning is built from the pieces its style gives, swept along the wall between start and end.
//
// The part maker "awnings" (order 36, kind "awning", group "structure"), core/src/parts/makers/AwningParts.cpp.
// Each awning gives one part <floor>_<awning>_Awning with closed solids: the pieces of the style, each a profile
// in (out, up) metres, out from the wall's outside face and up from the floor's level, extruded along the wall
// from start to end (pieces marked atEnds only stand at both ends, a few centimetres thick). Fabric faces are in
// the slot partSlot("Awning", "Awning", material) and frame faces in the frame surface slot with frameMaterial.
// On a curved wall the awning follows the wall in straight runs. No collision. Problems (object the awning):
// awning_wall_missing (warning: the wall is gone, the awning is left out), awning_outside_wall (warning: the range
// reaches past the wall's ends, so it is cut to fit, or nothing is left of it and it is left out),
// awning_style_unknown (warning: the style is not registered, the sloped style is built).

inline constexpr double kMinAwningProjection = 0.2;  // metres
inline constexpr double kMaxAwningProjection = 4.0;
inline constexpr double kMinAwningHeight = 0.5;
inline constexpr double kMaxAwningHeight = 20.0;
inline constexpr double kMaxAwningPitch = 60.0;      // degrees
inline constexpr double kMaxAwningValance = 1.0;
inline constexpr double kAwningEndThickness = 0.03;  // of an end piece

// Says what is wrong with the values of an awning as a plain sentence, with path in the status when it is not
// empty. Checks numbers are finite, projection 0.2 to 4, height 0.5 to 20, pitch 0 to 60, valance 0 to 1, start
// below end when both are set, and the style and material names.
Status checkAwningValues(const Awning& awning, const std::string& path);

// The same, without a path.
Status checkAwning(const Awning& awning);

enum class AwningSurface { Fabric, Frame };

// One closed solid of an awning: a convex or simple polygon of (out, up) points running anticlockwise, in metres
// out from the wall face and up from the floor's level.
struct AwningPiece {
    std::vector<std::pair<double, double>> section;
    AwningSurface surface = AwningSurface::Fabric;
    bool atEnds = false;
};

// A kind of awning, a registry entry: one file each in core/src/awnings/styles/. Adding one needs no other edit.
class AwningStyle {
public:
    virtual ~AwningStyle() = default;

    // Stable id stored in plan.json, for example "sloped".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Sloped".
    virtual std::string_view name() const = 0;
    // The pieces for these values. Height, projection, pitch and valance are already checked.
    virtual std::vector<AwningPiece> pieces(const Awning& awning) const = 0;
};

// Adds a style. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerAwningStyle(std::unique_ptr<AwningStyle> style);

struct AwningStyleRegistrar {
    explicit AwningStyleRegistrar(std::unique_ptr<AwningStyle> style);
};

// The style with this id. Null when there is none.
const AwningStyle* findAwningStyle(std::string_view id);
// Every style, sorted by id.
std::vector<const AwningStyle*> allAwningStyles();

// Where an awning stands on a wall of a given length: its range cut to the wall.
struct AwningRange {
    double from = 0.0;
    double to = 0.0;
    bool cut = false; // the range reached past the wall's ends, or nothing is left of it
    bool empty() const { return to - from <= 1e-6; }
};
AwningRange awningRange(const Awning& awning, double wallLength);

// A new awning over the whole of a wall face, with the defaults. Used by the app and the CLI.
Awning defaultAwning(const Id& wall, WallSide side);

}
