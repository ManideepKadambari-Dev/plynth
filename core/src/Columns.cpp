#include "plynth/core/Columns.h"

#include "plynth/core/WallGeometry.h"

#include "commands/CommandSupport.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>
#include <utility>

namespace plynth {

namespace {

constexpr double kPi = std::numbers::pi;

// The registered column shapes.
struct Registry {
    std::mutex mutex;
    std::vector<std::unique_ptr<ColumnShape>> shapes;
};

// The one registry.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether text is a well formed shape id: lower case letters, digits and "_", starting with a letter.
bool wellFormedShapeId(std::string_view id)
{
    if (id.empty() || id.size() > 64) return false;
    if (id.front() < 'a' || id.front() > 'z') return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// A square ring of this side, centred on the origin, running anticlockwise.
std::vector<Vec2> squareRing(double side)
{
    const double h = side / 2.0;
    return {{-h, -h}, {h, -h}, {h, h}, {-h, h}};
}

// A ring turned by an angle in degrees and moved to a place.
std::vector<Vec2> placed(const std::vector<Vec2>& ring, double degrees, double x, double y)
{
    const double a = degrees * kPi / 180.0;
    const double c = std::cos(a);
    const double s = std::sin(a);
    std::vector<Vec2> out;
    out.reserve(ring.size());
    for (const Vec2& p : ring) out.push_back({x + p.x * c - p.y * s, y + p.x * s + p.y * c});
    return out;
}

// A plan ring as an anticlockwise ring in world X and Y.
std::vector<Vec2> worldRing(const std::vector<Vec2>& planRing)
{
    return partgeometry::anticlockwise(partgeometry::worldRingOf(planRing));
}

// The top width of a column: its own, else its shape's.
double topWidthOf(const Column& column, const ColumnShape& shape)
{
    return column.topWidth.value_or(shape.defaultTopWidth(column.width));
}

}

// Adds a shape unless its id is taken or malformed.
bool registerColumnShape(std::unique_ptr<ColumnShape> shape)
{
    if (!shape || !wellFormedShapeId(shape->id())) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.shapes) {
        if (existing->id() == shape->id()) return false;
    }
    r.shapes.push_back(std::move(shape));
    return true;
}

ColumnShapeRegistrar::ColumnShapeRegistrar(std::unique_ptr<ColumnShape> shape)
{
    registerColumnShape(std::move(shape));
}

// Finds a shape by id.
const ColumnShape* findColumnShape(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& shape : r.shapes) {
        if (shape->id() == id) return shape.get();
    }
    return nullptr;
}

// Every shape, sorted by sort key and then id.
std::vector<const ColumnShape*> allColumnShapes()
{
    Registry& r = registry();
    std::vector<const ColumnShape*> out;
    {
        std::lock_guard lock(r.mutex);
        for (const auto& shape : r.shapes) out.push_back(shape.get());
    }
    std::sort(out.begin(), out.end(), [](const ColumnShape* a, const ColumnShape* b) {
        if (a->sortKey() != b->sortKey()) return a->sortKey() < b->sortKey();
        return a->id() < b->id();
    });
    return out;
}

// Checks the values of a column.
Status checkColumnValues(const Column& column, const std::string& path)
{
    if (!std::isfinite(column.x) || !std::isfinite(column.y)) {
        return fail(ErrorCode::InvalidValue, "The column position must be finite numbers.", path);
    }
    const ColumnShape* shape = findColumnShape(column.shape);
    if (!shape) {
        std::string known;
        for (const ColumnShape* s : allColumnShapes()) {
            if (!known.empty()) known += ", ";
            known += std::string(s->id());
        }
        return fail(ErrorCode::InvalidValue,
                    "The column shape \"" + column.shape + "\" is not known. Known shapes: " + known + ".", path + "/shape");
    }
    if (!inRange(column.width, kMinColumnWidth, kMaxColumnWidth)) {
        return fail(ErrorCode::InvalidValue, "The column width must be from 0.05 to 2 metres.", path + "/width");
    }
    if (column.topWidth && !inRange(*column.topWidth, kMinColumnWidth, kMaxColumnWidth)) {
        return fail(ErrorCode::InvalidValue, "The column top width must be from 0.05 to 2 metres.", path + "/top_width");
    }
    if (column.height && !(std::isfinite(*column.height) && *column.height > 0.0 && *column.height <= kMaxColumnHeight)) {
        return fail(ErrorCode::InvalidValue, "The column height must be above zero and at most 20 metres.", path + "/height");
    }
    if (!inRange(column.base, 0.0, kMaxColumnBlock)) {
        return fail(ErrorCode::InvalidValue, "The column base must be from 0 to 2 metres.", path + "/base");
    }
    if (!inRange(column.capital, 0.0, kMaxColumnBlock)) {
        return fail(ErrorCode::InvalidValue, "The column capital must be from 0 to 2 metres.", path + "/capital");
    }
    if (column.height && column.base + column.capital >= *column.height - 1e-9) {
        return fail(ErrorCode::InvalidValue, "The base and capital must leave some of the column's height for the shaft.", path + "/base");
    }
    if (!std::isfinite(column.rotation)) {
        return fail(ErrorCode::InvalidValue, "The column rotation must be a number.", path + "/rotation");
    }
    if (column.material && !detail::isMaterialName(*column.material)) {
        return fail(ErrorCode::InvalidValue, "The material \"" + *column.material + "\" is not a valid name.", path + "/material");
    }
    return {};
}

// Checks the kind and beam of a wall.
Status checkOpenWallValues(const Wall& wall, const std::string& path)
{
    if (wall.beam) {
        if (wall.kind != WallKind::Open) {
            return fail(ErrorCode::InvalidValue, "A beam can only be set on an open wall.", path + "/beam");
        }
        if (!inRange(*wall.beam, kMinBeamDepth, kMaxBeamDepth)) {
            return fail(ErrorCode::InvalidValue, "The beam depth must be from 0.05 to 2 metres.", path + "/beam");
        }
    }
    return {};
}

// Checks a column against the floor it stands on.
Status checkColumn(const Column& column, const Floor& floor)
{
    if (const Status s = checkColumnValues(column, std::string()); !s.ok()) return s;
    if (!column.height && column.base + column.capital >= floor.ceilingHeight - 1e-9) {
        return fail(ErrorCode::InvalidValue, "The base and capital are as high as the floor, so no shaft is left.");
    }
    return {};
}

// Checks a wall's kind and beam against the wall's height.
Status checkOpenWall(const Wall& wall, const Floor& floor)
{
    if (const Status s = checkOpenWallValues(wall, std::string()); !s.ok()) return s;
    if (wall.beam && *wall.beam > wallHeight(floor, wall) + 1e-9) {
        return fail(ErrorCode::InvalidValue, "The beam is deeper than the wall is high.");
    }
    return {};
}

// A wall is solid unless it is open.
bool isSolidWall(const Wall& wall)
{
    return wall.kind == WallKind::Solid;
}

// Curtain and log walls build their own openings.
bool wallBuildsOwnOpenings(const Wall& wall)
{
    return wall.kind == WallKind::Curtain || wall.kind == WallKind::Log;
}

// Whether any wall of the floor is solid.
bool anySolidWall(const Floor& floor)
{
    return std::any_of(floor.walls.begin(), floor.walls.end(), isSolidWall);
}

// The column's height, else the floor's ceiling height.
double columnHeight(const Floor& floor, const Column& column)
{
    return column.height.value_or(floor.ceilingHeight);
}

// Makes the faces and prisms of one column.
BuildPart columnPart(const Project& project, const Column& column, double bottom, double top, std::string object)
{
    BuildPart part;
    part.object = std::move(object);
    part.kind = "column";
    part.id = column.id;
    const ColumnShape* shape = findColumnShape(column.shape);
    if (!shape || !(top > bottom + 1e-9)) return part;
    const double topWidth = topWidthOf(column, *shape);
    const double widest = std::max(column.width, topWidth);
    const std::string slot = partSlot(project, Surface::WallOutside, column.material).slot;
    const double height = top - bottom;
    const double base = std::clamp(column.base, 0.0, height * 0.4);
    const double capital = std::clamp(column.capital, 0.0, height * 0.4);
    const double shaftBottom = bottom + base;
    const double shaftTop = top - capital;

    const std::vector<Vec2> foot = shape->section(column.width, topWidth, 0.0);
    part.bevel = foot.size() <= 8;
    const bool tapers = std::fabs(topWidth - column.width) > 1e-9;
    const auto ring = [&](const std::vector<Vec2>& section) {
        return worldRing(placed(section, column.rotation, column.x, column.y));
    };

    if (base > 0.0) {
        part.prisms.push_back({ring(squareRing(column.width * kColumnBlockScale)), {}, bottom, shaftBottom, slot, std::string()});
    }
    if (capital > 0.0) {
        part.prisms.push_back({ring(squareRing(topWidth * kColumnBlockScale)), {}, shaftTop, top, slot, std::string()});
    }
    if (!tapers) {
        part.prisms.push_back({ring(foot), {}, shaftBottom, shaftTop, slot, std::string()});
    } else {
        const std::vector<Vec2> low = ring(foot);
        const std::vector<Vec2> high = ring(shape->section(column.width, topWidth, 1.0));
        const std::size_t n = low.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            PartFace side;
            side.slot = slot;
            side.outline = {{low[i].x, low[i].y, shaftBottom}, {low[j].x, low[j].y, shaftBottom},
                            {high[j].x, high[j].y, shaftTop}, {high[i].x, high[i].y, shaftTop}};
            part.faces.push_back(std::move(side));
        }
        if (base <= 0.0) {
            PartFace cap;
            cap.slot = slot;
            for (auto it = low.rbegin(); it != low.rend(); ++it) cap.outline.push_back({it->x, it->y, shaftBottom});
            part.faces.push_back(std::move(cap));
        }
        if (capital <= 0.0) {
            PartFace cap;
            cap.slot = slot;
            for (const Vec2& p : high) cap.outline.push_back({p.x, p.y, shaftTop});
            part.faces.push_back(std::move(cap));
        }
    }

    const std::vector<Vec2> hullSection = (base > 0.0 || capital > 0.0) ? squareRing(widest * kColumnBlockScale)
                                                                       : shape->section(widest, widest, 0.0);
    part.collision.push_back({ring(hullSection), bottom, top});
    return part;
}

// The problems of the columns and open walls of one floor.
std::vector<BuildProblem> columnProblems(const Floor& floor)
{
    std::vector<BuildProblem> out;
    const auto warn = [&](const char* code, std::string message, const Id& object) {
        BuildProblem p;
        p.code = code;
        p.severity = BuildSeverity::Warning;
        p.message = std::move(message);
        p.floor = floor.id;
        p.object = object;
        p.step = std::string(kCheckStep);
        out.push_back(std::move(p));
    };
    for (const Column& column : floor.columns) {
        if (!findColumnShape(column.shape)) {
            warn("column_unknown_shape", "Column " + column.id + " has the unknown shape " + column.shape + ", so it is left out.",
                 column.id);
            continue;
        }
        bool inside = false;
        for (const Wall& wall : floor.walls) {
            if (!isSolidWall(wall)) continue;
            for (const std::vector<Vec2>& band : wallOutline(floor, wall)) {
                if (insidePolygon({column.x, column.y}, band)) inside = true;
            }
        }
        if (inside) warn("column_inside_wall", "Column " + column.id + " stands inside a wall.", column.id);
    }
    for (const Wall& wall : floor.walls) {
        if (wall.kind == WallKind::Open && wall.beam && *wall.beam > wallHeight(floor, wall) + 1e-9) {
            warn("open_wall_beam_too_deep", "The beam of open wall " + wall.id + " is deeper than the wall is high, so it is cut to fit.",
                 wall.id);
        }
        if (isSolidWall(wall) || wallBuildsOwnOpenings(wall)) continue;
        for (const Opening& opening : floor.openings) {
            if (opening.wall != wall.id) continue;
            warn("opening_on_open_wall", "Opening " + opening.id + " is on the open wall " + wall.id + ", so it is left out.",
                 opening.id);
        }
    }
    return out;
}

}
