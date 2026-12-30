#include "plynth/core/Render.h"
#include "plynth/core/native/NativeBuild.h"

#include "BuildLockFiles.h"
#include "FileIo.h"

#include "plynth/core/Build.h"
#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildJob.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Items.h"
#include "plynth/core/Openings.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/Rooms.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <exception>
#include <fstream>
#include <random>
#include <string>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr double kThreeQuarterYaw = 45.0;
constexpr double kThreeQuarterPitch = 25.0;
constexpr double kTopYaw = 0.0;

// The folders of a project a picture may not be written into.
constexpr std::array<std::wstring_view, 4> kGuardedFolders = {L"plans", L"build", L"export", L"pack"};

// A path in lower case with forward slashes, for comparing paths the way Windows does.
std::wstring folded(const fs::path& path)
{
    std::wstring text = path.lexically_normal().generic_wstring();
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    while (text.size() > 1 && text.back() == L'/') text.pop_back();
    return text;
}

// Says whether path is folder itself or somewhere below it.
bool isInside(const fs::path& path, const fs::path& folder)
{
    const std::wstring p = folded(path);
    const std::wstring f = folded(folder);
    return p == f || (p.size() > f.size() && p.compare(0, f.size(), f) == 0 && p[f.size()] == L'/');
}

// The plan of the last successful build. Empty when the file is missing or cannot be read.
std::optional<std::pair<Plan, std::string>> readBuilt(const fs::path& projectFolder)
{
    std::ifstream in(buildFolder(projectFolder) / pathFromUtf8(kBuiltPlanFileName), std::ios::binary);
    if (!in) return std::nullopt;
    const Json json = Json::parse(in, nullptr, false);
    if (!json.is_object() || !json.contains("plan") || !json.contains("plan_fingerprint")) return std::nullopt;
    if (!json["plan_fingerprint"].is_string()) return std::nullopt;
    PlanRead read = planFromJson(json["plan"]);
    if (!read.status.ok()) return std::nullopt;
    return std::make_pair(std::move(read.plan), json["plan_fingerprint"].get<std::string>());
}

// A file name beside out that no other render uses at the same time.
fs::path temporaryFor(const fs::path& out)
{
    std::random_device device;
    const unsigned value = device();
    char hex[9];
    std::snprintf(hex, sizeof(hex), "%08x", value);
    return out.parent_path() / (L"." + out.stem().wstring() + L".rendering-" + pathFromUtf8(hex).wstring() + L".png");
}

// Number formatting used in messages, without trailing zeros.
std::string number(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%g", value);
    return text;
}

constexpr double kDefaultTargetDistance = 6.0;
constexpr double kFrameFill = 2.0 / 3.0;
constexpr double kMinFramedRadius = 0.05;
constexpr int kInsideGridPerMetre = 10;
constexpr double kMaxInsideTilt = 60.0;
constexpr double kPi = 3.14159265358979323846;

// Degrees as radians.
double radians(double degrees)
{
    return degrees * kPi / 180.0;
}

// A camera that orbits a point, at a distance, yaw and pitch. Yaw 0 looks from the front of the plan (the
// bottom of the plan's picture) and yaw 90 from its right side. Pitch is the angle above level.
RenderCamera orbitCamera(Vec3 target, double distance, double yaw, double pitch, double fieldOfView)
{
    const double y = radians(yaw);
    const double p = radians(pitch);
    RenderCamera camera;
    camera.target = target;
    camera.position = {target.x + distance * std::sin(y) * std::cos(p), target.y - distance * std::cos(y) * std::cos(p),
                       target.z + distance * std::sin(p)};
    camera.fieldOfView = fieldOfView;
    return camera;
}

// Says whether a position is on the floor of a room: inside an outline and outside every hole.
bool onRoomFloor(const std::vector<std::vector<Vec2>>& rings, Vec2 position)
{
    bool inOutline = false;
    for (const auto& ring : rings) {
        if (!insidePolygon(position, ring)) continue;
        if (signedArea(ring) > 0.0) inOutline = true;
        else return false;
    }
    return inOutline;
}

// The point of the room's floor farthest from every wall face, on a 0.1 m grid; the first in x then y order
// when several tie. The room's label point when no grid point is on the floor.
Vec2 farthestFromWalls(const RoomShape& shape)
{
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const auto& ring : shape.floorArea) {
        for (Vec2 p : ring) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
    }
    const auto first = [&](double low) { return static_cast<long long>(std::ceil(low * kInsideGridPerMetre - 1e-9)); };
    const auto last = [&](double high) { return static_cast<long long>(std::floor(high * kInsideGridPerMetre + 1e-9)); };
    Vec2 best = shape.labelPoint;
    double bestDistance = -1.0;
    for (long long i = first(minX); i <= last(maxX); ++i) {
        for (long long j = first(minY); j <= last(maxY); ++j) {
            const Vec2 at{static_cast<double>(i) / kInsideGridPerMetre, static_cast<double>(j) / kInsideGridPerMetre};
            if (!onRoomFloor(shape.floorArea, at)) continue;
            double nearest = 1e300;
            for (const auto& ring : shape.floorArea) {
                for (size_t k = 0; k < ring.size(); ++k) {
                    nearest = std::min(nearest, projectOntoSegment(at, ring[k], ring[(k + 1) % ring.size()]).distance);
                }
            }
            if (nearest > bestDistance + 1e-9) {
                bestDistance = nearest;
                best = at;
            }
        }
    }
    return best;
}

// The object name of an item in the build: <asset>_<item>, or <generator>_<item>.
std::string itemObjectName(const Item& item)
{
    return (item.generator ? item.generator->name : item.asset) + "_" + item.id;
}

// A box in build world coordinates.
struct WorldBox {
    Vec3 low{1e300, 1e300, 1e300};
    Vec3 high{-1e300, -1e300, -1e300};

    void add(Vec3 p)
    {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
};

// Works out the camera and the list of objects to show from the options and the built plan.
Status planCamera(RenderPlan& plan, const RenderOptions& options)
{
    const Plan& built = plan.built;
    const int cameras = (options.target ? 1 : 0) + (options.frame ? 1 : 0) + (options.inside ? 1 : 0);
    if (cameras > 1) return fail(ErrorCode::InvalidValue, "Give only one of a target, a frame and an inside view.");
    if (options.fieldOfView && (!std::isfinite(*options.fieldOfView) || *options.fieldOfView < kMinFieldOfView ||
                                *options.fieldOfView > kMaxFieldOfView)) {
        return fail(ErrorCode::InvalidValue, "The field of view must be " + number(kMinFieldOfView) + " to " +
                                                 number(kMaxFieldOfView) + " degrees, not " + number(*options.fieldOfView) + ".");
    }
    if (options.distance) {
        if (!std::isfinite(*options.distance) || *options.distance < kMinRenderDistance || *options.distance > kMaxRenderDistance) {
            return fail(ErrorCode::InvalidValue, "The distance must be " + number(kMinRenderDistance) + " to " +
                                                     number(kMaxRenderDistance) + " metres, not " + number(*options.distance) + ".");
        }
        if (!options.target && !options.frame && !options.isolate) {
            return fail(ErrorCode::InvalidValue, "A distance needs a target, a frame or an isolated item.");
        }
    }

    const std::vector<double> levels = floorElevations(built);
    const auto levelOf = [&](const Floor& floor) {
        const auto index = floorIndex(built, floor.id);
        return index && *index < levels.size() ? levels[*index] : 0.0;
    };

    std::optional<Id> frameId = options.frame;
    if (options.isolate) {
        const Floor* floor = findFloorContaining(built, *options.isolate);
        const Item* item = floor ? findItem(*floor, *options.isolate) : nullptr;
        if (!item) return fail(ErrorCode::NotFound, "The last build has no item " + *options.isolate + ".");
        plan.showOnly.push_back(itemObjectName(*item));
        plan.showOnly.push_back(floor->id + "_Walls");
        plan.showOnly.push_back(floor->id + "_Thresholds");
        for (const Room& room : floor->rooms) plan.showOnly.push_back(floor->id + "_" + room.id + "_Floor");
        if (!options.target && !options.inside && !frameId) frameId = options.isolate;
    }

    if (options.target) {
        const RenderTarget& t = *options.target;
        const auto index = floorIndex(built, t.floor);
        if (!index) return fail(ErrorCode::NotFound, "The last build has no floor " + t.floor + ".");
        if (!std::isfinite(t.x) || !std::isfinite(t.y) || !std::isfinite(t.z)) {
            return fail(ErrorCode::InvalidValue, "The target position must be numbers.");
        }
        const Vec2 world = planToWorld({t.x, t.y});
        plan.camera = orbitCamera({world.x, world.y, levels[*index] + t.z}, options.distance.value_or(kDefaultTargetDistance),
                                  *plan.options.yaw, *plan.options.pitch, options.fieldOfView.value_or(kDefaultFieldOfView));
        return {};
    }

    if (frameId) {
        const Floor* floor = findFloorContaining(built, *frameId);
        const Item* item = floor ? findItem(*floor, *frameId) : nullptr;
        const Opening* opening = floor && !item ? findOpening(*floor, *frameId) : nullptr;
        if (!item && !opening) return fail(ErrorCode::NotFound, "The last build has no item or opening " + *frameId + ".");
        const double level = levelOf(*floor);
        WorldBox box;
        if (item) {
            for (Vec2 corner : itemFootprint(*item).corners) {
                const Vec2 world = planToWorld(corner);
                box.add({world.x, world.y, level + item->z});
                box.add({world.x, world.y, level + item->z + item->size.height});
            }
        } else {
            const OpeningPlacement placed = openingPlacement(*floor, *opening);
            if (!placed.valid) return fail(ErrorCode::InvalidValue, "The opening " + opening->id + " is not on a valid wall.");
            for (Vec2 corner : placed.footprint) {
                const Vec2 world = planToWorld(corner);
                box.add({world.x, world.y, level + opening->sill});
                box.add({world.x, world.y, level + opening->sill + opening->height});
            }
        }
        const Vec3 centre{(box.low.x + box.high.x) / 2, (box.low.y + box.high.y) / 2, (box.low.z + box.high.z) / 2};
        const double dx = box.high.x - box.low.x;
        const double dy = box.high.y - box.low.y;
        const double dz = box.high.z - box.low.z;
        const double radius = std::max(std::sqrt(dx * dx + dy * dy + dz * dz) / 2, kMinFramedRadius);
        const double fov = options.fieldOfView.value_or(kDefaultFieldOfView);
        const double aspect = static_cast<double>(options.width) / static_cast<double>(options.height);
        const double vertical = radians(fov) / 2;
        const double horizontal = std::atan(std::tan(vertical) * aspect);
        const double fitted = radius / (std::sin(std::min(vertical, horizontal)) * kFrameFill);
        const double distance = options.distance.value_or(std::clamp(fitted, kMinRenderDistance, kMaxRenderDistance));
        plan.camera = orbitCamera(centre, distance, *plan.options.yaw, *plan.options.pitch, fov);
        return {};
    }

    if (options.inside) {
        const RenderInside& in = *options.inside;
        const Floor* floor = findFloorContaining(built, in.room);
        const Room* room = floor ? findRoom(*floor, in.room) : nullptr;
        if (!room) return fail(ErrorCode::NotFound, "The last build has no room " + in.room + ".");
        if (!std::isfinite(in.eyeHeight) || in.eyeHeight <= 0.0 || in.eyeHeight >= floor->ceilingHeight) {
            return fail(ErrorCode::InvalidValue, "The eye height must be above 0 and below the ceiling height of " +
                                                     number(floor->ceilingHeight) + " metres, not " + number(in.eyeHeight) + ".");
        }
        if (in.x.has_value() != in.y.has_value()) {
            return fail(ErrorCode::InvalidValue, "Give both x and y for the standing point, or neither.");
        }
        const RoomShape shape = roomShape(*floor, *room);
        if (!shape.closed || shape.floorArea.empty()) {
            return fail(ErrorCode::InvalidValue, "The room " + room->id + " has no closed floor to stand on.");
        }
        Vec2 stand;
        if (in.x) {
            if (!std::isfinite(*in.x) || !std::isfinite(*in.y)) {
                return fail(ErrorCode::InvalidValue, "The standing point must be numbers.");
            }
            stand = {*in.x, *in.y};
            if (!onRoomFloor(shape.floorArea, stand)) {
                return fail(ErrorCode::InvalidValue, "The point " + number(stand.x) + ", " + number(stand.y) +
                                                         " is not in the room " + room->id + ".");
            }
        } else {
            stand = farthestFromWalls(shape);
        }
        const Vec2 world = planToWorld(stand);
        RenderCamera camera;
        camera.position = {world.x, world.y, levelOf(*floor) + in.eyeHeight};
        const double yaw = radians(*plan.options.yaw);
        const double tilt = radians(*plan.options.pitch);
        camera.target = {camera.position.x - std::sin(yaw) * std::cos(tilt), camera.position.y + std::cos(yaw) * std::cos(tilt),
                         camera.position.z - std::sin(tilt)};
        camera.fieldOfView = options.fieldOfView.value_or(kDefaultInsideFieldOfView);
        plan.camera = camera;
    }
    return {};
}

}

// "three-quarter" or "top".
std::string_view renderViewName(RenderView view)
{
    return view == RenderView::Top ? "top" : "three-quarter";
}

// The view for a name, or empty when the name is unknown.
std::optional<RenderView> renderViewFromName(std::string_view name)
{
    if (name == "three-quarter") return RenderView::ThreeQuarter;
    if (name == "top") return RenderView::Top;
    return std::nullopt;
}

// The yaw of the options, or the view's.
double renderYaw(const RenderOptions& options)
{
    if (options.yaw) return *options.yaw;
    return options.view == RenderView::Top ? kTopYaw : kThreeQuarterYaw;
}

// The pitch of the options, or the view's.
double renderPitch(const RenderOptions& options)
{
    if (options.pitch) return *options.pitch;
    return options.view == RenderView::Top ? kMaxRenderPitch : kThreeQuarterPitch;
}

// Checks everything a render needs, in the order a user would fix it: the project, the build, the options.
RenderPlan prepareRender(const fs::path& folder, const Project& marked, const RenderOptions& options)
{
    RenderPlan plan;
    plan.options = options;
    std::error_code ec;
    plan.folder = fs::absolute(folder, ec).lexically_normal();
    if (ec) plan.folder = folder.lexically_normal();

    if (!isProjectFolder(plan.folder)) {
        plan.status = fail(ErrorCode::NotAProject, "The folder " + pathToUtf8(plan.folder) + " holds no project.");
        return plan;
    }

    const fs::path build = buildFolder(plan.folder);
    const fs::path lock = build / pathFromUtf8(kBuildLockFileName);
    if (fs::exists(lock, ec) && lockfile::lockIsLive(lock)) {
        plan.status = fail(ErrorCode::InUse, "A build or an export of this project is running. Render when it ends.");
        return plan;
    }

    plan.glb = build / pathFromUtf8(kBuildGlbFileName);
    auto built = readBuilt(plan.folder);
    if (!built || !fs::is_regular_file(plan.glb, ec)) {
        plan.status = fail(ErrorCode::NotFound, "There is no build of this project. Build the project first.");
        return plan;
    }
    plan.built = std::move(built->first);
    plan.current = built->second == planFingerprint(marked);

    if (options.width < kMinRenderSide || options.width > kMaxRenderSide || options.height < kMinRenderSide ||
        options.height > kMaxRenderSide) {
        plan.status = fail(ErrorCode::InvalidValue, "The picture size must be " + std::to_string(kMinRenderSide) +
                                                        " to " + std::to_string(kMaxRenderSide) +
                                                        " pixels on each side, not " + std::to_string(options.width) +
                                                        "x" + std::to_string(options.height) + ".");
        return plan;
    }
    if (options.yaw && (!std::isfinite(*options.yaw) || *options.yaw < 0.0 || *options.yaw >= 360.0)) {
        plan.status = fail(ErrorCode::InvalidValue, "The yaw must be at least 0 and below 360 degrees, not " +
                                                        number(*options.yaw) + ".");
        return plan;
    }
    const bool inside = options.inside.has_value();
    const double lowestPitch = inside ? -kMaxInsideTilt : kMinRenderPitch;
    const double highestPitch = inside ? kMaxInsideTilt : kMaxRenderPitch;
    if (options.pitch && (!std::isfinite(*options.pitch) || *options.pitch < lowestPitch || *options.pitch > highestPitch)) {
        plan.status = fail(ErrorCode::InvalidValue, "The pitch must be " + number(lowestPitch) + " to " + number(highestPitch) +
                                                        " degrees, not " + number(*options.pitch) + ".");
        return plan;
    }
    plan.options.yaw = options.yaw ? *options.yaw : (inside ? 0.0 : renderYaw(options));
    plan.options.pitch = options.pitch ? *options.pitch : (inside ? 0.0 : renderPitch(options));

    if (options.lighting) {
        if (Status checked = checkLighting(*options.lighting); !checked.ok()) {
            plan.status = checked;
            return plan;
        }
    }
    plan.lighting = resolveLighting(options.lighting ? *options.lighting : marked.settings.lighting);

    if (options.cutFloor) {
        const auto& floors = plan.built.floors;
        const auto it = std::find_if(floors.begin(), floors.end(), [&](const Floor& f) { return f.id == *options.cutFloor; });
        if (it == floors.end()) {
            plan.status = fail(ErrorCode::NotFound, "The last build has no floor " + *options.cutFloor + ".");
            return plan;
        }
        plan.cutFloorIndex = static_cast<int>(it - floors.begin());
    }

    if (!options.hideFloors.empty() && !options.showFloors.empty()) {
        plan.status = fail(ErrorCode::InvalidValue, "Give the floors to hide or the floors to show, not both.");
        return plan;
    }
    if (!options.hideFloors.empty() || !options.showFloors.empty()) {
        const auto& floors = plan.built.floors;
        const bool listIsShown = !options.showFloors.empty();
        const std::vector<Id>& named = listIsShown ? options.showFloors : options.hideFloors;
        std::vector<bool> listed(floors.size(), false);
        for (const Id& id : named) {
            const auto it = std::find_if(floors.begin(), floors.end(), [&](const Floor& f) { return f.id == id; });
            if (it == floors.end()) {
                plan.status = fail(ErrorCode::NotFound, "The last build has no floor " + id + ".");
                return plan;
            }
            listed[static_cast<size_t>(it - floors.begin())] = true;
        }
        for (size_t i = 0; i < floors.size(); ++i) {
            if (listed[i] != listIsShown) plan.hiddenFloorIndexes.push_back(static_cast<int>(i));
        }
        if (plan.hiddenFloorIndexes.size() == floors.size()) {
            plan.status = fail(ErrorCode::InvalidValue, "Every floor would be hidden. Leave at least one floor in the picture.");
            return plan;
        }
    }

    if (Status camera = planCamera(plan, options); !camera.ok()) {
        plan.status = camera;
        return plan;
    }

    fs::path out = options.out;
    if (out.empty()) out = fs::path(pathFromUtf8(kRendersFolderName)) / (pathFromUtf8(renderViewName(options.view)).wstring() + L".png");
    if (out.is_relative()) out = plan.folder / out;
    out = out.lexically_normal();
    std::wstring extension = out.extension().wstring();
    for (wchar_t& c : extension) c = static_cast<wchar_t>(std::towlower(c));
    if (out.filename().empty() || out.stem().empty() || extension != L".png") {
        plan.status = fail(ErrorCode::InvalidValue, "The picture file must end in .png: " + pathToUtf8(out) + ".");
        return plan;
    }
    for (std::wstring_view guarded : kGuardedFolders) {
        if (isInside(out, plan.folder / fs::path(guarded))) {
            plan.status = fail(ErrorCode::InvalidValue, "A picture may not be written into the project's " +
                                                            pathToUtf8(fs::path(guarded)) + " folder. Use renders/.");
            return plan;
        }
    }
    if (fs::is_directory(out, ec)) {
        plan.status = fail(ErrorCode::InvalidValue, pathToUtf8(out) + " is a folder, not a picture file.");
        return plan;
    }
    plan.out = out;
    return plan;
}

// Prepares, lets the renderer draw into a temporary file, checks it and puts it in place.
RenderReport renderBuilding(const fs::path& folder, const Project& marked, const RenderOptions& options,
                            const SceneRenderer& renderer, std::stop_token stop)
{
    RenderReport report;
    report.options = options;
    const RenderPlan plan = prepareRender(folder, marked, options);
    if (!plan.status.ok()) {
        report.status = plan.status;
        return report;
    }
    report.options = plan.options;
    report.current = plan.current;
    report.lighting = plan.lighting;
    report.camera = plan.camera;
    report.showOnly = plan.showOnly;
    if (plan.cutFloorIndex >= 0) report.cutFloor = plan.built.floors[static_cast<size_t>(plan.cutFloorIndex)].id;
    for (int index : plan.hiddenFloorIndexes) report.hiddenFloors.push_back(plan.built.floors[static_cast<size_t>(index)].id);
    if (!renderer) {
        report.status = fail(ErrorCode::GraphicsUnavailable, "This program cannot draw the 3D view. Run plynth render from the installed Plynth.");
        return report;
    }
    if (stop.stop_requested()) {
        report.status = fail(ErrorCode::Cancelled, "The render was stopped.");
        return report;
    }

    std::error_code ec;
    fs::create_directories(plan.out.parent_path(), ec);
    if (!fs::is_directory(plan.out.parent_path(), ec)) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(plan.out.parent_path()) + " could not be created.");
        return report;
    }

    const RenderShot shot{plan, temporaryFor(plan.out)};
    const auto cleanUp = [&]() {
        std::error_code ignored;
        fs::remove(shot.temporaryPng, ignored);
    };
    Status drawn;
    try {
        drawn = renderer(shot, stop);
    } catch (const std::exception& error) {
        drawn = fail(ErrorCode::RenderFailed, std::string("The 3D view failed: ") + error.what());
    }
    if (drawn.ok() && stop.stop_requested()) drawn = fail(ErrorCode::Cancelled, "The render was stopped.");
    if (!drawn.ok()) {
        cleanUp();
        report.status = drawn;
        return report;
    }
    int width = 0;
    int height = 0;
    if (!readPngSize(shot.temporaryPng, width, height)) {
        cleanUp();
        report.status = fail(ErrorCode::RenderFailed, "The 3D view gave no picture.");
        return report;
    }
    if (width != plan.options.width || height != plan.options.height) {
        cleanUp();
        report.status = fail(ErrorCode::RenderFailed, "The 3D view gave a picture of " + std::to_string(width) + "x" +
                                                          std::to_string(height) + " instead of " +
                                                          std::to_string(plan.options.width) + "x" +
                                                          std::to_string(plan.options.height) + ".");
        return report;
    }
    if (Status moved = fileio::renameOver(shot.temporaryPng, plan.out); !moved.ok()) {
        cleanUp();
        report.status = moved;
        return report;
    }
    report.file = plan.out;
    report.width = width;
    report.height = height;
    if (!plan.current) {
        BuildProblem problem;
        problem.code = "build_out_of_date";
        problem.severity = BuildSeverity::Warning;
        problem.message = "The plan changed since the last build. The picture shows the last build.";
        problem.step = "render";
        report.problems.push_back(std::move(problem));
    }
    return report;
}

// The result object of a render.
Json renderReportToJson(const RenderReport& report)
{
    Json json = Json::object();
    json["file"] = pathToUtf8(report.file);
    json["width"] = report.width;
    json["height"] = report.height;
    json["view"] = std::string(renderViewName(report.options.view));
    json["yaw"] = renderYaw(report.options);
    json["pitch"] = renderPitch(report.options);
    json["floor"] = report.cutFloor.empty() ? Json(nullptr) : Json(report.cutFloor);
    json["roofs"] = report.options.showRoofs;
    json["current"] = report.current;
    if (report.camera) {
        const RenderCamera& c = *report.camera;
        json["camera"] = {{"position", {c.position.x, c.position.y, c.position.z}},
                          {"target", {c.target.x, c.target.y, c.target.z}},
                          {"field_of_view", c.fieldOfView}};
    } else {
        json["camera"] = nullptr;
    }
    json["show_only"] = Json(report.showOnly);
    if (!report.hiddenFloors.empty()) json["hidden_floors"] = Json(report.hiddenFloors);
    if (report.lighting.sun) {
        json["sun"] = {{"azimuth", report.lighting.position.azimuth}, {"elevation", report.lighting.position.elevation}};
    } else {
        json["sun"] = nullptr;
    }
    return json;
}

// Reads the size from the IHDR chunk that every PNG starts with.
bool readPngSize(const fs::path& file, int& width, int& height)
{
    std::ifstream in(file, std::ios::binary);
    unsigned char head[24] = {};
    if (!in.read(reinterpret_cast<char*>(head), sizeof(head))) return false;
    static constexpr unsigned char kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!std::equal(std::begin(kSignature), std::end(kSignature), head)) return false;
    if (head[12] != 'I' || head[13] != 'H' || head[14] != 'D' || head[15] != 'R') return false;
    const auto big = [&](int at) {
        return (static_cast<long long>(head[at]) << 24) | (head[at + 1] << 16) | (head[at + 2] << 8) | head[at + 3];
    };
    const long long w = big(16);
    const long long h = big(20);
    if (w <= 0 || h <= 0 || w > 1'000'000 || h > 1'000'000) return false;
    width = static_cast<int>(w);
    height = static_cast<int>(h);
    return true;
}

}
