#pragma once

#include "BuildGeometry.h"
#include "BuildProblem.h"
#include "Lighting.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Pictures of the last build (DESIGN.md section 7.18). Core checks the build, the options and the output path,
// and writes the answer. The drawing itself is a SceneRenderer that the program around core gives it: the app
// draws with its own real-time 3D view, the same scene as the 3D page. Core never starts Blender for a picture.
// The app's "Save 3D picture" and "plynth render" both call renderBuilding.
//
// A render reads build/built-plan.json and build/building.fbx (with build/preview/ when it is there). It never
// builds and writes nothing but the PNG. A plan changed since the build still gives a picture, with the warning
// build_out_of_date.
//
// Cameras: without a target, frame, inside or isolate the camera orbits the whole building at the view's yaw and
// pitch, as before. Otherwise core works the camera out (RenderPlan::camera) from the built plan:
//   target    looks at a point from distance metres away at yaw and pitch.
//   frame     looks at an item or opening of the built plan, close enough that its bounding box fills about
//             two thirds of the picture, at yaw and pitch; distance, when given, wins.
//   inside    stands in a room at eyeHeight above its floor, at (x, y) when given, otherwise at the point of the
//             room's floor farthest from its walls, looking along yaw with pitch taken as a tilt below level
//             (0 when not given); the floors above and the roofs are not hidden, the ceiling closes the view.
//   isolate   shows only an item, the walls of its floor and the floor faces of its floor (showOnly), framed as
//             frame does; with no frame of its own, frame is the isolated item.
// At most one of target, frame and inside. Angles in degrees, lengths in metres, positions on the plan.

inline constexpr std::string_view kRendersFolderName = "renders";
inline constexpr int kMinRenderSide = 64;
inline constexpr int kMaxRenderSide = 4096;
inline constexpr double kMinRenderPitch = 2.0;
inline constexpr double kMaxRenderPitch = 89.9;
inline constexpr double kDefaultEyeHeight = 1.6;
inline constexpr double kMinRenderDistance = 0.3;
inline constexpr double kMaxRenderDistance = 1000.0;
inline constexpr double kDefaultFieldOfView = 45.0;  // degrees, up and down, the 3D view's own
inline constexpr double kDefaultInsideFieldOfView = 75.0;
inline constexpr double kMinFieldOfView = 10.0;
inline constexpr double kMaxFieldOfView = 120.0;

enum class RenderView {
    ThreeQuarter, // "three-quarter": from the front right, yaw 45, pitch 25
    Top,          // "top": straight down, yaw 0, pitch 89.9
};

std::string_view renderViewName(RenderView view);
std::optional<RenderView> renderViewFromName(std::string_view name);

// A point to look at: x and y on the plan of floor, z above that floor's level.
struct RenderTarget {
    Id floor;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    bool operator==(const RenderTarget&) const = default;
};

// Where to stand for an inside view. x and y empty: the room's own point (see above).
struct RenderInside {
    Id room;
    std::optional<double> x;
    std::optional<double> y;
    double eyeHeight = kDefaultEyeHeight;

    bool operator==(const RenderInside&) const = default;
};

struct RenderOptions {
    int width = 1280;
    int height = 720;
    RenderView view = RenderView::ThreeQuarter;
    std::optional<double> yaw;   // degrees, 0 to below 360; empty: the view's own
    std::optional<double> pitch; // degrees, kMinRenderPitch to kMaxRenderPitch; empty: the view's own; inside: tilt
                                 // below level, -60 to 60, empty 0
    std::optional<Id> cutFloor;  // show this floor and the ones below it, without its roofs
    bool showRoofs = true;
    // Floors left out of the picture, with everything on them. showFloors lists the floors that stay (every
    // other floor is left out); hideFloors lists the ones that go. Give at most one of them; both empty: no
    // floor is left out. Works together with cutFloor: a floor above the cut is hidden anyway.
    std::vector<Id> hideFloors;
    std::vector<Id> showFloors;
    // Empty: renders/<view>.png in the project folder. Relative: inside the project folder. Absolute: as it is.
    std::filesystem::path out;
    // Cameras, see above.
    std::optional<RenderTarget> target;
    std::optional<double> distance; // kMinRenderDistance to kMaxRenderDistance
    std::optional<Id> frame;        // an item or opening id
    std::optional<RenderInside> inside;
    std::optional<Id> isolate;      // an item id
    std::optional<double> fieldOfView; // kMinFieldOfView to kMaxFieldOfView; empty: kDefaultFieldOfView, inside
                                       // kDefaultInsideFieldOfView
    // Sun and sky for this picture only. Empty: the project's (ProjectSettings::lighting). Checked with
    // checkLighting.
    std::optional<Lighting> lighting;
};

// The yaw and pitch a render uses: the options' own, or the view's.
double renderYaw(const RenderOptions& options);
double renderPitch(const RenderOptions& options);

// A camera worked out by core, in build world coordinates (BuildGeometry.h). It looks from position at target
// with Z up; fieldOfView is vertical, in degrees.
struct RenderCamera {
    Vec3 position;
    Vec3 target;
    double fieldOfView = kDefaultFieldOfView;

    bool operator==(const RenderCamera&) const = default;
};

// Everything a renderer needs, checked and made absolute.
struct RenderPlan {
    // NotFound without a build, for an unknown cut, hidden or shown floor, or for a target floor, frame, room or isolated item the
    // built plan does not have; InUse while a build or an export runs; InvalidValue for a size, angle, distance,
    // field of view, lighting or path out of range, for both hideFloors and showFloors, for every floor left out, for more than one of target, frame and inside, or for an
    // inside point not in the room; NotAProject when the folder holds no project.
    Status status;
    Plan built;                  // read from build/built-plan.json
    std::filesystem::path folder; // the project folder, absolute
    std::filesystem::path fbx;   // build/building.fbx, absolute
    std::filesystem::path out;   // the PNG to write, absolute
    RenderOptions options;       // with yaw and pitch filled in
    int cutFloorIndex = -1;      // the cut floor's place in built.floors, -1 for none
    std::vector<int> hiddenFloorIndexes; // places in built.floors of the floors left out, ascending
    bool current = false;        // the build matches the plan as it is now
    std::optional<RenderCamera> camera; // empty: the orbit of the whole building, as before
    // Object names of the build (BuildJob.h, Name rules) the renderer shows, every other object hidden. Empty:
    // everything (less the cut floor's rules above).
    std::vector<std::string> showOnly;
    ResolvedLighting lighting;   // the options' lighting or the project's, resolved
};

// Checks a render without drawing anything. The output must end in .png and may not be inside the project's
// plans/, build/, export/ or pack/ folders. A stale build lock does not count as running.
RenderPlan prepareRender(const std::filesystem::path& folder, const Project& marked, const RenderOptions& options);

// One picture to draw into temporaryPng, a PNG of exactly the plan's width and height, within the time limit.
struct RenderShot {
    const RenderPlan& plan;
    std::filesystem::path temporaryPng;
    std::chrono::seconds timeout{60};
};

// Draws one shot. Returns GraphicsUnavailable when the 3D view cannot start, RenderFailed when it gives no usable
// picture (only the background), Cancelled when stop was asked for.
using SceneRenderer = std::function<Status(const RenderShot&, std::stop_token)>;

struct RenderReport {
    Status status;
    std::filesystem::path file; // the PNG written, absolute; empty on failure
    int width = 0;
    int height = 0;
    RenderOptions options;      // as used, yaw and pitch filled in
    bool current = false;
    Id cutFloor;                // empty for none
    std::vector<Id> hiddenFloors; // ids of the floors left out, in build order
    std::optional<RenderCamera> camera;
    std::vector<std::string> showOnly;
    ResolvedLighting lighting;
    std::vector<BuildProblem> problems; // warnings such as build_out_of_date
};

// prepareRender, then the renderer draws into a temporary file beside the output, and only a good picture of the
// right size replaces an existing PNG. A failure or a cancel leaves the old one. No renderer: GraphicsUnavailable.
RenderReport renderBuilding(const std::filesystem::path& folder, const Project& marked, const RenderOptions& options,
                            const SceneRenderer& renderer, std::stop_token stop = {});

// The result of "plynth render": file, width, height, view, yaw, pitch, floor (null for none), roofs, current, and
// from 0.3.0 camera ({"position": [x, y, z], "target": [x, y, z], "field_of_view"} or null), show_only (a list,
// empty for everything) and sun ({"azimuth", "elevation"} or null when the sun is off). Paths are absolute, UTF-8,
// forward slashes. From 0.3.1 hidden_floors (a list of floor ids) is there only when a floor was left out. Problems are not in it; the CLI gives them as warnings.
Json renderReportToJson(const RenderReport& report);

// Reads the width and height of a PNG file from its header. False when the file is not a PNG.
bool readPngSize(const std::filesystem::path& file, int& width, int& height);

}
