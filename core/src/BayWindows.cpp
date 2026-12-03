#include "plynth/core/BayWindows.h"

#include "commands/CommandSupport.h"

#include "plynth/core/OpeningShapes.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

namespace plynth {

namespace {

struct ShapeRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<BayShape>> shapes;
};

// The one shape registry, made on first use so registrars in any file can use it while the program starts.
ShapeRegistry& shapeRegistry()
{
    static ShapeRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isLowerName(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// How far a wall end may be from the bay's wall line to count as in line with it, in metres.
constexpr double kInLine = 1e-3;

// The side of its wall a bay stands on: its own side when set, otherwise the face that looks into no room.
WallSide baySide(const Floor& floor, const Wall& wall, const WallCurve& curve, const BayWindow& bay)
{
    if (bay.side) return *bay.side;
    const Vec2 centre = pointAlong(curve, bay.offset);
    const Vec2 right = rightOf(tangentAlong(curve, bay.offset));
    const double reach = wall.thickness / 2.0 + kBuildFaceProbe;
    const auto inRoom = [&](double sign) {
        return !roomAt(floor, {centre.x + right.x * sign * reach, centre.y + right.y * sign * reach}).empty();
    };
    if (inRoom(1.0) && !inRoom(-1.0)) return WallSide::Left;
    return WallSide::Right;
}

// The first straight wall of a floor in line with the line through centre along way that runs under the whole bay.
// Null when there is none.
const Wall* wallInLine(const Floor& floor, Vec2 centre, Vec2 way, double half)
{
    for (const Wall& w : floor.walls) {
        const WallCurve c = wallCurve(floor, w);
        if (!c.valid || c.curved || !(c.length > 0.0)) continue;
        const Vec2 a = pointAlong(c, 0.0);
        const Vec2 b = pointAlong(c, c.length);
        const auto across = [&](Vec2 p) { return std::fabs(way.x * (p.y - centre.y) - way.y * (p.x - centre.x)); };
        if (across(a) > kInLine || across(b) > kInLine) continue;
        const double sa = (a.x - centre.x) * way.x + (a.y - centre.y) * way.y;
        const double sb = (b.x - centre.x) * way.x + (b.y - centre.y) * way.y;
        if (std::min(sa, sb) > -half + 1e-6 || std::max(sa, sb) < half - 1e-6) continue;
        return &w;
    }
    return nullptr;
}

}

// Adds a shape unless its id is taken or badly formed.
bool registerBayShape(std::unique_ptr<BayShape> shape)
{
    if (!shape) return false;
    const std::string id(shape->id());
    if (!isLowerName(id)) return false;
    ShapeRegistry& r = shapeRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.shapes) {
        if (existing->id() == id) return false;
    }
    r.shapes.push_back(std::move(shape));
    return true;
}

// Adds the shape to the registry when the program starts.
BayShapeRegistrar::BayShapeRegistrar(std::unique_ptr<BayShape> shape)
{
    registerBayShape(std::move(shape));
}

// Finds a shape by its id.
const BayShape* findBayShape(std::string_view id)
{
    ShapeRegistry& r = shapeRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& shape : r.shapes) {
        if (shape->id() == id) return shape.get();
    }
    return nullptr;
}

// Lists every shape by sort key, then id.
std::vector<const BayShape*> allBayShapes()
{
    ShapeRegistry& r = shapeRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const BayShape*> out;
    for (const auto& shape : r.shapes) out.push_back(shape.get());
    std::sort(out.begin(), out.end(), [](const BayShape* a, const BayShape* b) {
        if (a->sortKey() != b->sortKey()) return a->sortKey() < b->sortKey();
        return a->id() < b->id();
    });
    return out;
}

// The outline of a bay by its own shape, or the canted one when its shape is unknown.
std::vector<Vec2> bayWindowOutline(const BayWindow& bay)
{
    const BayShape* shape = findBayShape(bay.shape);
    if (!shape) shape = findBayShape("canted");
    if (!shape) return {};
    return shape->outline(bay);
}

// Checks the values of a bay window by the plan file's rules.
Status checkBayWindowValues(const BayWindow& bay, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    const auto badName = [](const std::optional<std::string>& m) { return m && !detail::isMaterialName(*m); };
    if (!std::isfinite(bay.offset) || bay.offset < -1e-9) return bad("The bay window offset must be zero or more.", "offset");
    if (!inRange(bay.width, kMinBayWidth, kMaxBayWidth)) return bad("The bay window width must be from 0.6 to 8 metres.", "width");
    if (!inRange(bay.projection, kMinBayProjection, kMaxBayProjection)) {
        return bad("The bay window projection must be from 0.2 to 3 metres.", "projection");
    }
    if (!isLowerName(bay.shape)) return bad("The bay window shape must be a lower case name.", "shape");
    if (!inRange(bay.angle, kMinBayAngle, kMaxBayAngle)) return bad("The bay window angle must be from 5 to 85 degrees.", "angle");
    if (!inRange(bay.base, 0.0, kMaxBayBase)) return bad("The bay window base must be from 0 to 10 metres.", "base");
    if (!inRange(bay.sill, 0.0, kMaxBaySill)) return bad("The bay window sill must be from 0 to 3 metres.", "sill");
    if (!inRange(bay.height, kMinBayHeight, kMaxBayHeight)) return bad("The bay window height must be from 0.3 to 6 metres.", "height");
    if (!isLowerName(bay.roofType)) return bad("The bay window roof type must be a lower case name.", "roof_type");
    if (!inRange(bay.roofPitch, 0.0, kMaxRoofPitch)) return bad("The bay window roof pitch must be from 0 to 75 degrees.", "roof_pitch");
    if (badName(bay.material)) return bad("The material \"" + *bay.material + "\" is not a valid name.", "material");
    if (badName(bay.roofMaterial)) return bad("The material \"" + *bay.roofMaterial + "\" is not a valid name.", "roof_material");
    if (badName(bay.frameMaterial)) return bad("The material \"" + *bay.frameMaterial + "\" is not a valid name.", "frame_material");
    return {};
}

// Checks a bay window a command would set on a floor.
Status checkBayWindow(const BayWindow& bay, const Plan& plan, const Floor& floor)
{
    if (const Status s = checkBayWindowValues(bay, ""); !s.ok()) return s;
    const BayShape* shape = findBayShape(bay.shape);
    if (!shape) return fail(ErrorCode::InvalidValue, "There is no bay window shape " + bay.shape + ".");
    RoofSettings roof;
    roof.type = bay.roofType;
    roof.pitch = bay.roofPitch;
    roof.overhang = kBayRoofOverhang;
    roof.parapet = 0.0;
    if (const Status s = checkRoofSettings(roof); !s.ok()) return s;

    const Wall* wall = findWall(floor, bay.wall);
    if (!wall) return fail(ErrorCode::NotFound, "There is no wall " + bay.wall + " on this floor.");
    const WallCurve curve = wallCurve(floor, *wall);
    if (!curve.valid) return fail(ErrorCode::InvalidValue, "The wall " + wall->id + " has a point missing.");
    if (curve.curved) return fail(ErrorCode::InvalidValue, "A bay window needs a straight wall, and wall " + wall->id + " is curved.");
    const WallSpan span = wallSpan(floor, *wall);
    if (bay.offset - bay.width / 2.0 < span.start - kOpeningTouchTolerance ||
        bay.offset + bay.width / 2.0 > span.end + kOpeningTouchTolerance) {
        return fail(ErrorCode::InvalidValue, "The bay window does not fit along the free part of wall " + wall->id + ".");
    }
    const double height = wallHeight(floor, *wall);
    if (bay.base + bay.sill + bay.height > height + kOpeningTouchTolerance) {
        return fail(ErrorCode::InvalidValue, "The bay window's glass reaches above the top of wall " + wall->id + ".");
    }

    const std::vector<Vec2> outline = shape->outline(bay);
    bool shaped = outline.size() >= 2;
    for (std::size_t i = 0; shaped && i < outline.size(); ++i) {
        const Vec2& p = outline[i];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.y < -1e-9 || std::fabs(p.x) > bay.width / 2.0 + 1e-9) shaped = false;
        if (shaped && i + 1 < outline.size() && distance(p, outline[i + 1]) < kMinBayPane - 1e-9) shaped = false;
        if (shaped && i > 0 && p.x < outline[i - 1].x - 1e-9) shaped = false;
    }
    if (!shaped) {
        return fail(ErrorCode::InvalidValue,
                    "The sides of this bay window would be too short or reach past its width. Make it wider or shallower, or change the angle.");
    }

    const std::optional<std::size_t> own = floorIndex(plan, floor.id);
    if (bay.toFloor) {
        const std::optional<std::size_t> top = floorIndex(plan, *bay.toFloor);
        if (!top) return fail(ErrorCode::NotFound, "There is no floor " + *bay.toFloor + ".");
        if (own && *top < *own) return fail(ErrorCode::InvalidValue, "A bay window can only run up to its own floor or one above it.");
    }

    for (const BayWindow& other : floor.bayWindows) {
        if (other.id == bay.id || other.wall != bay.wall) continue;
        if (std::fabs(other.offset - bay.offset) < (other.width + bay.width) / 2.0 - kOpeningTouchTolerance) {
            return fail(ErrorCode::InvalidValue, "The bay window overlaps bay window " + other.id + " on wall " + wall->id + ".");
        }
    }
    BayStorey storey;
    storey.floorIndex = own.value_or(0);
    storey.wall = wall->id;
    storey.offset = bay.offset;
    storey.side = baySide(floor, *wall, curve, bay);
    BayWindow named = bay;
    if (named.id.empty()) named.id = std::string(kBayWindowIdPrefix);
    const Opening opening = bayWindowOpening(named, storey, 0, height);
    if (const Status s = checkOpeningFit(floor, opening); !s.ok()) return s;
    return {};
}

// A bay window with the defaults on a wall.
BayWindow defaultBayWindow(const Id& wall, double offset)
{
    BayWindow b;
    b.wall = wall;
    b.offset = offset;
    return b;
}

// Finds the storeys a bay runs through.
BayStoreys bayWindowStoreys(const Plan& plan, std::size_t ownIndex, const BayWindow& bay)
{
    BayStoreys out;
    if (ownIndex >= plan.floors.size()) return out;
    const Floor& own = plan.floors[ownIndex];
    const Wall* wall = findWall(own, bay.wall);
    if (!wall) return out;
    const WallCurve curve = wallCurve(own, *wall);
    if (!curve.valid || curve.curved || !(curve.length > 0.0)) return out;

    const Vec2 way = tangentAlong(curve, 0.0);
    const Vec2 centre = pointAlong(curve, bay.offset);
    const WallSide side = baySide(own, *wall, curve, bay);
    const Vec2 right = rightOf(way);
    const double sign = side == WallSide::Right ? 1.0 : -1.0;
    const Vec2 outward{right.x * sign, right.y * sign};
    out.storeys.push_back({ownIndex, wall->id, bay.offset, side});

    std::size_t last = ownIndex;
    if (bay.toFloor) {
        const std::optional<std::size_t> top = floorIndex(plan, *bay.toFloor);
        if (!top || *top < ownIndex) out.cut = true;
        else last = *top;
    }
    for (std::size_t k = ownIndex + 1; k <= last; ++k) {
        const Floor& floor = plan.floors[k];
        const Wall* host = wallInLine(floor, centre, way, bay.width / 2.0);
        if (!host) {
            out.cut = true;
            break;
        }
        const WallCurve c = wallCurve(floor, *host);
        const Vec2 from = pointAlong(c, 0.0);
        const Vec2 t = tangentAlong(c, 0.0);
        const Vec2 r = rightOf(t);
        BayStorey storey;
        storey.floorIndex = k;
        storey.wall = host->id;
        storey.offset = (centre.x - from.x) * t.x + (centre.y - from.y) * t.y;
        storey.side = r.x * outward.x + r.y * outward.y > 0.0 ? WallSide::Right : WallSide::Left;
        out.storeys.push_back(std::move(storey));
    }
    return out;
}

// The id of the opening a bay cuts on one of its storeys.
Id bayWindowOpeningId(const BayWindow& bay, std::size_t storey)
{
    if (storey == 0) return bay.id + "_o";
    return bay.id + "_o" + std::to_string(storey + 1);
}

// The plain opening a bay cuts into its wall on one storey.
Opening bayWindowOpening(const BayWindow& bay, const BayStorey& storey, std::size_t k, double wallHeight)
{
    Opening o;
    o.id = bayWindowOpeningId(bay, k);
    o.wall = storey.wall;
    o.offset = storey.offset;
    o.type = OpeningType::Plain;
    o.shape = std::string(kRectangleShapeId);
    o.width = std::max(bay.width - 2.0 * kBayPostWidth, kBayPostWidth);
    const double bottom = k == 0 ? bay.base : 0.0;
    const double head = std::min(bottom + bay.sill + bay.height, wallHeight);
    o.sill = bottom;
    o.height = head - bottom;
    o.autoFrame = false;
    return o;
}

// Cuts the opening of every bay window into its walls on each storey it runs through.
Project withBayWindows(const Project& project)
{
    Project out = project;
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        for (const BayWindow& bay : project.plan.floors[i].bayWindows) {
            const BayStoreys found = bayWindowStoreys(project.plan, i, bay);
            for (std::size_t k = 0; k < found.storeys.size(); ++k) {
                const BayStorey& storey = found.storeys[k];
                Floor& floor = out.plan.floors[storey.floorIndex];
                const Wall* wall = findWall(floor, storey.wall);
                if (!wall) break;
                Opening opening = bayWindowOpening(bay, storey, k, wallHeight(floor, *wall));
                if (!checkOpeningFit(floor, opening).ok()) break;
                floor.openings.push_back(std::move(opening));
            }
        }
    }
    return out;
}

}
