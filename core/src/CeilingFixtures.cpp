#include "plynth/core/CeilingFixtures.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Rooms.h"

#include "NamedRegistry.h"
#include "commands/CommandSupport.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace plynth {

namespace {

constexpr double kMinSpacing = 0.1;
constexpr double kMaxSpacing = 20.0;
constexpr int kMaxCount = kMaxFixturePlaces;
constexpr double kMaxEdgeOffset = 10.0;
constexpr double kMaxPower = 500.0;
constexpr double kSamePlace = 1e-3;

// The one registry of fixture kinds.
detail::NamedRegistry<FixtureKind>& kindRegistry()
{
    static detail::NamedRegistry<FixtureKind> instance;
    return instance;
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool within(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// The outlines and holes of a room's floor and the box round its outlines, in plan metres.
struct RoomArea {
    std::vector<std::vector<Vec2>> outlines;
    std::vector<std::vector<Vec2>> holes;
    Vec2 low{1e300, 1e300};
    Vec2 high{-1e300, -1e300};
    Vec2 label;

    // Says whether a plan point is on the floor: inside an outline and in no hole.
    bool holds(Vec2 p) const
    {
        const bool in = std::any_of(outlines.begin(), outlines.end(), [&](const auto& ring) { return insidePolygon(p, ring); });
        return in && std::none_of(holes.begin(), holes.end(), [&](const auto& ring) { return insidePolygon(p, ring); });
    }
};

// The floor area of a room. No outlines when the room is gone or its walls do not close.
RoomArea roomArea(const Floor& floor, const Id& roomId)
{
    RoomArea area;
    const Room* room = findRoom(floor, roomId);
    if (!room) return area;
    const RoomShape shape = roomShape(floor, *room);
    if (!shape.closed) return area;
    for (const std::vector<Vec2>& ring : shape.floorArea) {
        if (signedArea(ring) > 0.0) {
            area.outlines.push_back(ring);
            for (const Vec2& p : ring) {
                area.low = {std::min(area.low.x, p.x), std::min(area.low.y, p.y)};
                area.high = {std::max(area.high.x, p.x), std::max(area.high.y, p.y)};
            }
        } else {
            area.holes.push_back(ring);
        }
    }
    area.label = shape.labelPoint;
    return area;
}

// Places spacing apart along a span from low to high, as many as fit, centred in the span. One in the middle when
// the span is shorter than nothing.
std::vector<double> spread(double low, double high, double spacing)
{
    const double span = high - low;
    if (span < 0.0) return {(low + high) / 2.0};
    const int n = static_cast<int>(std::floor(span / spacing + 1e-9)) + 1;
    const double first = (low + high) / 2.0 - (n - 1) * spacing / 2.0;
    std::vector<double> out;
    for (int i = 0; i < n; ++i) out.push_back(first + i * spacing);
    return out;
}

// Adds a point unless one is already there.
void addOnce(std::vector<Vec2>& points, Vec2 p)
{
    for (const Vec2& q : points) {
        if (distance(p, q) < kSamePlace) return;
    }
    points.push_back(p);
}

// Adds a place when it is on the floor; with once, only when no place is there yet. Says whether the layout may go
// on: false once it has more places than kMaxFixturePlaces, so a huge room or a tiny spacing stops early.
bool place(std::vector<Vec2>& out, const RoomArea& area, Vec2 p, bool once)
{
    if (area.holds(p)) {
        if (once)
            addOnce(out, p);
        else
            out.push_back(p);
    }
    return out.size() <= static_cast<std::size_t>(kMaxFixturePlaces);
}

// A grid spacing apart, kept at least edgeOffset in from the box of the room.
std::vector<Vec2> gridPoints(const RoomArea& area, const FixtureSet& set)
{
    std::vector<Vec2> out;
    for (const double y : spread(area.low.y + set.edgeOffset, area.high.y - set.edgeOffset, set.spacing)) {
        for (const double x : spread(area.low.x + set.edgeOffset, area.high.x - set.edgeOffset, set.spacing)) {
            if (!place(out, area, {x, y}, false)) return out;
        }
    }
    return out;
}

// A row along every wall of the room, edgeOffset in from it, spacing apart.
std::vector<Vec2> edgePoints(const RoomArea& area, const FixtureSet& set)
{
    std::vector<Vec2> out;
    for (const std::vector<Vec2>& ring : area.outlines) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            const double length = distance(a, b);
            if (length < 1e-9 || length < 2.0 * set.edgeOffset) continue;
            const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
            // An outline has a positive signedArea, so the floor lies to the left of each edge.
            const Vec2 in{-d.y, d.x};
            for (const double t : spread(set.edgeOffset, length - set.edgeOffset, set.spacing)) {
                if (!place(out, area, {a.x + d.x * t + in.x * set.edgeOffset, a.y + d.y * t + in.y * set.edgeOffset}, true)) {
                    return out;
                }
            }
        }
    }
    return out;
}

// count places spread evenly over the box of the room less edgeOffset, in rows that suit its shape, with the last
// row centred. Places off the floor are left out.
std::vector<Vec2> countPoints(const RoomArea& area, const FixtureSet& set)
{
    std::vector<Vec2> out;
    if (set.count <= 0) return out;
    double x0 = area.low.x + set.edgeOffset;
    double x1 = area.high.x - set.edgeOffset;
    double y0 = area.low.y + set.edgeOffset;
    double y1 = area.high.y - set.edgeOffset;
    if (x1 < x0) x0 = x1 = (area.low.x + area.high.x) / 2.0;
    if (y1 < y0) y0 = y1 = (area.low.y + area.high.y) / 2.0;
    const double w = std::max(x1 - x0, 1e-6);
    const double h = std::max(y1 - y0, 1e-6);
    const int n = set.count;
    const int columns = std::clamp(static_cast<int>(std::lround(std::sqrt(n * w / h))), 1, n);
    const int rows = (n + columns - 1) / columns;
    const double cell = (x1 - x0) / columns;
    for (int j = 0; j < rows; ++j) {
        const int inRow = std::min(columns, n - j * columns);
        const double shift = (columns - inRow) * cell / 2.0;
        const double y = y0 + (j + 0.5) * (y1 - y0) / rows;
        for (int i = 0; i < inRow; ++i) place(out, area, {x0 + shift + (i + 0.5) * cell, y}, false);
    }
    return out;
}

// The places of a set's layout that are on the floor of its room, in layout order. At most one more than
// kMaxFixturePlaces, which shows the layout was cut short.
std::vector<Vec2> layoutPlaces(const Floor& floor, const FixtureSet& set)
{
    const RoomArea area = roomArea(floor, set.room);
    if (area.outlines.empty()) return {};
    std::vector<Vec2> points;
    if (set.layout == "point") {
        place(points, area, set.at ? Vec2{set.at->x, set.at->y} : area.label, false);
    } else if (set.layout == "edge") {
        points = edgePoints(area, set);
    } else if (set.layout == "count") {
        points = countPoints(area, set);
    } else if (set.spacing > 0.0) {
        points = gridPoints(area, set);
    }
    return points;
}

}

// Adds a kind unless its id is taken or badly formed.
bool registerFixtureKind(std::unique_ptr<FixtureKind> kind)
{
    return kindRegistry().add(std::move(kind));
}

FixtureKindRegistrar::FixtureKindRegistrar(std::unique_ptr<FixtureKind> kind)
{
    registerFixtureKind(std::move(kind));
}

// Finds a kind by its id.
const FixtureKind* findFixtureKind(std::string_view id)
{
    return kindRegistry().find(id);
}

// Lists every kind in order.
std::vector<const FixtureKind*> allFixtureKinds()
{
    return kindRegistry().all();
}

// Checks each value of a fixture set against the rules of plan.json. A kind that is not registered is allowed
// here: the build reports it.
Status checkFixtureSetValues(const FixtureSet& set, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!detail::isRegistryId(set.kind)) return bad("The fixture kind must be a lower case name.", "kind");
    if (set.layout != "grid" && set.layout != "edge" && set.layout != "count" && set.layout != "point") {
        return bad("The fixture layout must be grid, edge, count or point.", "layout");
    }
    if (!within(set.spacing, kMinSpacing, kMaxSpacing)) return bad("The fixture spacing must be from 0.1 to 20 metres.", "spacing");
    if (set.count < 0 || set.count > kMaxCount) return bad("The fixture count must be from 0 to 500.", "count");
    if (!within(set.edgeOffset, 0.0, kMaxEdgeOffset)) return bad("The fixture edge offset must be from 0 to 10 metres.", "edge_offset");
    if (set.at && (!std::isfinite(set.at->x) || !std::isfinite(set.at->y))) {
        return bad("The fixture position must be finite numbers.", "at");
    }
    if (!std::isfinite(set.rotation)) return bad("The fixture rotation must be a finite number.", "rotation");
    if (set.power && !within(*set.power, 0.0, kMaxPower)) return bad("The fixture power must be from 0 to 500 watts.", "power");
    if (set.material && !detail::isMaterialName(*set.material)) {
        return bad("The material \"" + *set.material + "\" is not a valid name.", "material");
    }
    return {};
}

// The places of the fixtures of a set on the floor of its room, by its layout, at most kMaxFixturePlaces of them.
// Places off the floor are left out.
std::vector<PlanXY> fixturePositions(const Floor& floor, const FixtureSet& set)
{
    std::vector<Vec2> points = layoutPlaces(floor, set);
    if (points.size() > static_cast<std::size_t>(kMaxFixturePlaces)) points.resize(static_cast<std::size_t>(kMaxFixturePlaces));
    std::vector<PlanXY> out;
    out.reserve(points.size());
    for (const Vec2& p : points) out.push_back({p.x, p.y});
    return out;
}

// Says whether the layout of a set gives more places than kMaxFixturePlaces, so fixturePositions keeps only the first.
bool fixturePositionsCapped(const Floor& floor, const FixtureSet& set)
{
    return layoutPlaces(floor, set).size() > static_cast<std::size_t>(kMaxFixturePlaces);
}

}
