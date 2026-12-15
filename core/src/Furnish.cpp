#include "plynth/core/Furnish.h"

#include "plynth/core/InteriorStyles.h"
#include "plynth/core/Items.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SeededChoice.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

struct Registry {
    std::mutex mutex;
    std::vector<std::unique_ptr<FurnishPreset>> presets;
};

// The one registry, a function local static so start up order does not matter.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether text is a well formed preset id: lower case letters, digits and "_", starting with a letter.
bool wellFormedPresetId(std::string_view id)
{
    if (id.empty() || id.size() > 64 || id.front() < 'a' || id.front() > 'z') return false;
    for (char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

constexpr double kEdgeMin = 0.3;        // wall face edges shorter than this are not used
constexpr double kWallGap = 0.002;      // space left between an item's back and the wall face
constexpr double kSlide = 0.25;         // step between places along a wall
constexpr double kInset = 0.005;        // corners are tested this far inside the footprint
constexpr double kDoorSide = 0.05;      // a door's zone is this much wider than the door on each side
constexpr double kMinOverlap = kItemOverlapArea;
constexpr int kConfirmTries = 24;       // candidates asked of checkItem, best first

using Polygon = std::vector<Vec2>;

// Says whether a list of names holds one.
bool holds(const std::vector<std::string>& names, std::string_view name)
{
    return std::find(names.begin(), names.end(), name) != names.end();
}

// Says whether an asset is among those tried first: named first by the preference, or tagged with the style.
bool inFirstGroup(const AssetChoice& asset, const FurnishPreference& preference, const std::string& style)
{
    return holds(preference.first, asset.id) || (!style.empty() && holds(asset.tags, style));
}

// Puts the assets in the order of a preference: its first ids in their order, then the ones tagged with the style as
// they stand, then its fallback ids in their order, then the rest as they stand. Assets already come in id order with
// the tagged ones first.
void orderByPreference(std::vector<AssetChoice>& assets, const FurnishPreference& preference, const std::string& style)
{
    if (preference.first.empty() && preference.fallback.empty()) return;
    const auto rank = [&](const AssetChoice& a) -> std::pair<int, std::size_t> {
        const auto first = std::find(preference.first.begin(), preference.first.end(), a.id);
        if (first != preference.first.end()) return {0, static_cast<std::size_t>(first - preference.first.begin())};
        if (!style.empty() && holds(a.tags, style)) return {1, 0};
        const auto fallback = std::find(preference.fallback.begin(), preference.fallback.end(), a.id);
        if (fallback != preference.fallback.end()) return {2, static_cast<std::size_t>(fallback - preference.fallback.begin())};
        return {3, 0};
    };
    std::stable_sort(assets.begin(), assets.end(), [&](const AssetChoice& a, const AssetChoice& b) { return rank(a) < rank(b); });
}

// The area two convex polygons share, by clipping one with the other.
double overlapArea(const Polygon& a, const Polygon& b)
{
    const double orientation = signedArea(b) >= 0.0 ? 1.0 : -1.0;
    Polygon clipped = a;
    for (std::size_t i = 0; i < b.size() && !clipped.empty(); ++i) {
        const Vec2 e0 = b[i];
        const Vec2 e1 = b[(i + 1) % b.size()];
        auto side = [&](Vec2 p) { return orientation * ((e1.x - e0.x) * (p.y - e0.y) - (e1.y - e0.y) * (p.x - e0.x)); };
        Polygon next;
        for (std::size_t j = 0; j < clipped.size(); ++j) {
            const Vec2 p = clipped[j];
            const Vec2 q = clipped[(j + 1) % clipped.size()];
            const double sp = side(p);
            const double sq = side(q);
            if (sp >= 0.0) next.push_back(p);
            if ((sp >= 0.0) != (sq >= 0.0)) {
                const double t = sp / (sp - sq);
                next.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t});
            }
        }
        clipped = std::move(next);
    }
    return clipped.size() < 3 ? 0.0 : std::fabs(signedArea(clipped));
}

// The floor of a room as outlines and holes.
struct RoomArea {
    std::vector<Polygon> outlines;
    std::vector<Polygon> holes;
    Vec2 label;
    double area = 0.0;
};

// Says whether a point is inside the room's floor: inside an outline and outside every hole.
bool insideRoom(const RoomArea& area, Vec2 p)
{
    bool in = false;
    for (const Polygon& o : area.outlines) in = in || insidePolygon(p, o);
    if (!in) return false;
    for (const Polygon& h : area.holes) {
        if (insidePolygon(p, h)) return false;
    }
    return true;
}

// A place an item could stand, before it is checked.
struct Pose {
    Vec2 centre;
    double rotation = 0.0;
    double score = 0.0;
    double edgeLength = 0.0;
    double along = 0.0; // along its wall, for the corner test
};

// The rotation, in degrees from 0 up to 360, whose front is the given direction.
double rotationFacing(Vec2 front)
{
    return normalizeRotation(std::atan2(-front.x, front.y) * 180.0 / std::numbers::pi);
}

// The footprint polygon of a box of this size at a place.
Polygon footprintAt(Vec2 centre, double rotation, double width, double depth)
{
    Item box;
    box.x = centre.x;
    box.y = centre.y;
    box.rotation = rotation;
    box.size = {width, depth, 1.0};
    const ItemFootprint fp = itemFootprint(box);
    return Polygon(fp.corners.begin(), fp.corners.end());
}

// The clear space in front of an item and beside it, as a polygon.
Polygon clearanceBox(Vec2 centre, double rotation, const ItemSize& size, double front, double side)
{
    Item box;
    box.rotation = rotation;
    const Vec2 f = itemFront(box);
    const Vec2 c{centre.x + f.x * (size.depth / 2.0 + front / 2.0), centre.y + f.y * (size.depth / 2.0 + front / 2.0)};
    return footprintAt(c, rotation, size.width + 2.0 * side, front);
}

// The distance from a point to a segment.
double distanceToSegment(Vec2 p, Vec2 a, Vec2 b)
{
    return projectOntoSegment(p, a, b).distance;
}

// An area marked on the plan.
struct Zone {
    Polygon box;
    double minHeight = 0.0; // only items taller than this are kept out; 0 keeps out everything
};

// The zone in front of an opening, on the room's side of its wall.
std::optional<Zone> openingZone(const Floor& floor, const Room& room, const Opening& opening, const Wall& wall, double clearance,
                                double minHeight)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return std::nullopt;
    const Vec2 mid = pointAlong(curve, opening.offset);
    const Vec2 tangent = tangentAlong(curve, opening.offset);
    const Vec2 right = rightOf(tangent);
    const double reach = wall.thickness / 2.0 + 0.1;
    int sign = 0;
    if (roomAt(floor, {mid.x + right.x * reach, mid.y + right.y * reach}) == room.id) sign = 1;
    else if (roomAt(floor, {mid.x - right.x * reach, mid.y - right.y * reach}) == room.id) sign = -1;
    if (sign == 0) return std::nullopt;
    const Vec2 n{right.x * sign, right.y * sign};
    const double half = opening.width / 2.0 + kDoorSide;
    const double depth = wall.thickness / 2.0 + clearance;
    const Vec2 a{mid.x - tangent.x * half, mid.y - tangent.y * half};
    const Vec2 b{mid.x + tangent.x * half, mid.y + tangent.y * half};
    Zone zone;
    zone.box = {a, b, {b.x + n.x * depth, b.y + n.y * depth}, {a.x + n.x * depth, a.y + n.y * depth}};
    zone.minHeight = minHeight;
    return zone;
}

// What one furnishing run knows about the room.
struct Context {
    const Floor& floor;
    const Room& room;
    RoomArea area;
    std::vector<Zone> zones;
    std::vector<Vec2> doors;
    Floor working;                       // the floor with the items placed so far, for checkItem
    std::vector<Polygon> footprints;     // everything standing on the floor, existing and placed
    std::vector<Polygon> clearances;     // the free space in front of the placed items
    std::vector<std::string> clearanceOwner; // the slot id of each clearance box
    std::vector<std::string> footprintOwner; // the slot id of each footprint, empty for existing items
    int counter = 0;
};

// Whether two polygons share more than a hair of area.
bool overlaps(const Polygon& a, const Polygon& b)
{
    return overlapArea(a, b) > kMinOverlap;
}

// Reads the room's floor area.
std::optional<RoomArea> readArea(const Floor& floor, const Room& room)
{
    const RoomShape shape = roomShape(floor, room);
    if (!shape.closed || shape.floorArea.empty()) return std::nullopt;
    RoomArea area;
    for (const Polygon& ring : shape.floorArea) {
        if (ring.size() < 3) continue;
        (signedArea(ring) > 0.0 ? area.outlines : area.holes).push_back(ring);
    }
    if (area.outlines.empty()) return std::nullopt;
    area.label = shape.labelPoint;
    area.area = shape.area;
    return area;
}

// The places along the wall faces of the room where an item of this size could stand with its back against one.
std::vector<Pose> wallPoses(const Context& c, const FurnishSlot& slot, const ItemSize& size, const Item* previous)
{
    std::vector<Pose> out;
    for (const Polygon& outline : c.area.outlines) {
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Vec2 a = outline[i];
            const Vec2 b = outline[(i + 1) % outline.size()];
            const double length = distance(a, b);
            if (length < std::max(kEdgeMin, size.width - 1e-9)) continue;
            const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
            Vec2 n{-d.y, d.x};
            const Vec2 probe{(a.x + b.x) / 2.0 + n.x * 0.05, (a.y + b.y) / 2.0 + n.y * 0.05};
            if (!insideRoom(c.area, probe)) n = {-n.x, -n.y};
            if (!insideRoom(c.area, {(a.x + b.x) / 2.0 + n.x * 0.05, (a.y + b.y) / 2.0 + n.y * 0.05})) continue;
            std::vector<double> places;
            const double first = size.width / 2.0;
            const double last = length - size.width / 2.0;
            if (slot.where == FurnishWhere::Corner) {
                places = {first, last};
            } else {
                for (double t = first; t <= last + 1e-9; t += kSlide) places.push_back(t);
                places.push_back(last);
                places.push_back(length / 2.0);
            }
            if (previous && slot.prefer == FurnishPrefer::Packed) {
                // Places that touch the previous item of the slot, when it stands against this wall face.
                const SegmentProjection at = projectOntoSegment({previous->x, previous->y}, a, b);
                if (at.distance < previous->size.depth / 2.0 + kWallGap + 0.02) {
                    const double step = previous->size.width / 2.0 + size.width / 2.0 + 0.002;
                    for (const double t : {at.offset - step, at.offset + step}) {
                        if (t >= first - 1e-9 && t <= last + 1e-9) places.push_back(t);
                    }
                }
            }
            for (const double t : places) {
                Pose p;
                const double off = size.depth / 2.0 + kWallGap;
                p.centre = {a.x + d.x * t + n.x * off, a.y + d.y * t + n.y * off};
                p.rotation = rotationFacing(n);
                p.edgeLength = length;
                p.along = t;
                if (slot.where == FurnishWhere::Corner) {
                    // The end of the footprint on the wall side must touch a second wall.
                    const double end = t <= length / 2.0 ? 0.0 : length;
                    const Vec2 corner{a.x + d.x * end + n.x * 0.01, a.y + d.y * end + n.y * 0.01};
                    bool touches = false;
                    for (const Polygon& o : c.area.outlines) {
                        for (std::size_t j = 0; j < o.size(); ++j) {
                            if (&o == &outline && j == i) continue;
                            touches = touches || distanceToSegment(corner, o[j], o[(j + 1) % o.size()]) < 0.03;
                        }
                    }
                    if (!touches) continue;
                }
                double score = 0.0;
                if (slot.prefer == FurnishPrefer::Longest) {
                    score = length;
                } else if (slot.prefer == FurnishPrefer::FarFromDoor) {
                    double nearest = 100.0;
                    for (const Vec2& door : c.doors) nearest = std::min(nearest, distance(door, p.centre));
                    score = nearest;
                } else if (previous) {
                    score = -distance({previous->x, previous->y}, p.centre);
                } else {
                    score = length * 10.0 - t;
                }
                if (slot.centred) score -= std::fabs(t - length / 2.0) * 0.1;
                p.score = score;
                out.push_back(p);
            }
        }
    }
    return out;
}

// The place relative to another item for InFront and Beside slots, best first.
std::vector<Pose> relativePoses(const FurnishSlot& slot, const ItemSize& size, const Item& target, int index)
{
    std::vector<Pose> out;
    const Vec2 front = itemFront(target);
    if (slot.where == FurnishWhere::InFront) {
        const double side = index % 2 == 0 ? 1.0 : -1.0;
        for (const double factor : {1.0, 0.85, 0.7}) {
            const double gap = std::max(0.02, slot.gap * factor);
            const double reach = target.size.depth / 2.0 + gap + size.depth / 2.0;
            Pose p;
            p.centre = {target.x + front.x * side * reach, target.y + front.y * side * reach};
            p.rotation = rotationFacing({-front.x * side, -front.y * side});
            p.score = factor;
            out.push_back(p);
        }
    } else {
        const double r = target.rotation * std::numbers::pi / 180.0;
        const Vec2 right{std::cos(r), std::sin(r)};
        const double side = index % 2 == 0 ? 1.0 : -1.0;
        const double reach = target.size.width / 2.0 + slot.gap + size.width / 2.0;
        Pose p;
        p.centre = {target.x + right.x * side * reach, target.y + right.y * side * reach};
        p.rotation = target.rotation;
        out.push_back(p);
    }
    return out;
}

// Says whether an item of this size at this pose passes the quick checks: inside the room, clear of doors,
// windows and the items and free spaces already there.
bool passes(const Context& c, const FurnishSlot& slot, const ItemSize& size, const Pose& pose, const std::string& targetSlot)
{
    const Polygon box = footprintAt(pose.centre, pose.rotation, size.width, size.depth);
    for (const Vec2& corner : box) {
        const Vec2 toward{pose.centre.x - corner.x, pose.centre.y - corner.y};
        const double len = std::max(1e-9, std::hypot(toward.x, toward.y));
        const Vec2 inside{corner.x + toward.x / len * kInset, corner.y + toward.y / len * kInset};
        if (!insideRoom(c.area, inside)) return false;
    }
    for (const Zone& zone : c.zones) {
        if (size.height > zone.minHeight && overlaps(box, zone.box)) return false;
    }
    for (std::size_t i = 0; i < c.footprints.size(); ++i) {
        if (overlaps(box, c.footprints[i])) return false;
    }
    for (std::size_t i = 0; i < c.clearances.size(); ++i) {
        if (!targetSlot.empty() && c.clearanceOwner[i] == targetSlot) continue;
        if (overlaps(box, c.clearances[i])) return false;
    }
    if (slot.frontClearance > 0.0 || slot.sideClearance > 0.0) {
        const Polygon clear = clearanceBox(pose.centre, pose.rotation, size, slot.frontClearance, slot.sideClearance);
        Item probe;
        probe.rotation = pose.rotation;
        const Vec2 f = itemFront(probe);
        const double reach = size.depth / 2.0 + std::max(0.0, slot.frontClearance) * 0.5;
        if (!insideRoom(c.area, {pose.centre.x + f.x * reach, pose.centre.y + f.y * reach})) return false;
        for (std::size_t i = 0; i < c.footprints.size(); ++i) {
            if (!targetSlot.empty() && c.footprintOwner[i] == targetSlot) continue;
            if (overlaps(clear, c.footprints[i])) return false;
        }
    }
    return true;
}

// The problems checkItem reports that make a place unusable.
bool usable(const std::vector<ItemProblem>& problems)
{
    for (const ItemProblem& p : problems) {
        switch (p.kind) {
        case ItemProblemKind::NoRoom:
        case ItemProblemKind::OutsideRoom:
        case ItemProblemKind::OverlapsItem:
        case ItemProblemKind::OverlapsWall:
        case ItemProblemKind::TooTall:
            return false;
        default:
            break;
        }
    }
    return true;
}

// Whether an asset suits a slot.
bool suits(const AssetChoice& asset, const FurnishSlot& slot)
{
    if (!(asset.size.width > 0.0 && asset.size.depth > 0.0 && asset.size.height > 0.0)) return false;
    if (slot.maxWidth > 0.0 && asset.size.width > slot.maxWidth) return false;
    for (const std::string& category : slot.categories) {
        if (holds(asset.categories, category)) return true;
    }
    return false;
}

}

bool registerFurnishPreset(std::unique_ptr<FurnishPreset> preset)
{
    if (!preset || !wellFormedPresetId(preset->id())) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.presets) {
        if (existing->id() == preset->id()) return false;
    }
    r.presets.push_back(std::move(preset));
    return true;
}

FurnishPresetRegistrar::FurnishPresetRegistrar(std::unique_ptr<FurnishPreset> preset)
{
    registerFurnishPreset(std::move(preset));
}

const FurnishPreset* findFurnishPreset(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& p : r.presets) {
        if (p->id() == id) return p.get();
    }
    return nullptr;
}

std::vector<const FurnishPreset*> allFurnishPresets()
{
    Registry& r = registry();
    std::vector<const FurnishPreset*> out;
    {
        std::lock_guard lock(r.mutex);
        for (const auto& p : r.presets) out.push_back(p.get());
    }
    std::sort(out.begin(), out.end(), [](const FurnishPreset* a, const FurnishPreset* b) {
        if (a->sortKey() != b->sortKey()) return a->sortKey() < b->sortKey();
        return a->id() < b->id();
    });
    return out;
}

const FurnishPreset* furnishPresetForRoomType(std::string_view roomType)
{
    for (const FurnishPreset* p : allFurnishPresets()) {
        if (p->roomType() == roomType) return p;
    }
    return nullptr;
}

// Fills the preset's slots one by one with the best fitting asset and place.
FurnishPlan planFurnishing(const Floor& floor, const Room& room, const FurnishPreset& preset,
                           const std::vector<AssetChoice>& assetsIn, std::uint32_t seed, const FurnishPreference& preference)
{
    FurnishPlan plan;
    if (!findRoom(floor, room.id)) {
        plan.status = fail(ErrorCode::NotFound, "There is no room " + room.id + " on this floor.");
        return plan;
    }
    const std::optional<RoomArea> area = readArea(floor, room);
    if (!area) {
        plan.status = fail(ErrorCode::InvalidValue, "The walls of room " + room.id + " do not close, so it cannot be furnished.");
        return plan;
    }
    std::vector<AssetChoice> assets = assetsIn;
    std::sort(assets.begin(), assets.end(), [](const AssetChoice& a, const AssetChoice& b) { return a.id < b.id; });
    // Assets tagged with the room's interior style come first, so a slot takes one of them when any fits.
    const std::string style = room.interiorStyle.value_or(std::string());
    assets = assetsForStyle(assets, style);
    orderByPreference(assets, preference, style);

    Context c{floor, room, *area, {}, {}, floor, {}, {}, {}, {}, 0};
    for (const Opening& o : floor.openings) {
        const Wall* wall = findWall(floor, o.wall);
        if (!wall || std::find(room.walls.begin(), room.walls.end(), o.wall) == room.walls.end()) continue;
        if (o.type == OpeningType::Window) {
            if (auto zone = openingZone(floor, room, o, *wall, kWindowClearance, o.sill)) c.zones.push_back(*zone);
        } else if (o.type == OpeningType::Door) {
            if (auto zone = openingZone(floor, room, o, *wall, std::max(kDoorClearance, o.width), 0.0)) c.zones.push_back(*zone);
            const WallCurve curve = wallCurve(floor, *wall);
            if (curve.valid) c.doors.push_back(pointAlong(curve, o.offset));
        }
    }
    for (const Item& item : floor.items) {
        if (item.wall) continue;
        const ItemFootprint fp = itemFootprint(item);
        c.footprints.emplace_back(fp.corners.begin(), fp.corners.end());
        c.footprintOwner.emplace_back();
    }

    std::map<std::string, std::vector<Item>> placedBySlot;
    for (const FurnishSlot& slot : preset.fillSlots()) {
        if (slot.minRoomArea > c.area.area) continue;
        std::vector<const AssetChoice*> fitting;
        for (const AssetChoice& a : assets) {
            if (suits(a, slot)) fitting.push_back(&a);
        }
        const auto skip = [&](std::string reason) {
            if (slot.required) plan.skipped.push_back({slot.id, std::move(reason)});
        };
        if (fitting.empty()) {
            std::string names;
            for (const std::string& cat : slot.categories) names += (names.empty() ? "" : ", ") + cat;
            skip("The library has no asset in the category " + names + ".");
            continue;
        }
        const Item* target = nullptr;
        if (slot.where == FurnishWhere::InFront || slot.where == FurnishWhere::Beside) {
            const auto found = placedBySlot.find(slot.target);
            if (found == placedBySlot.end() || found->second.empty()) {
                skip("The " + slot.id + " goes by the " + slot.target + ", which was not placed.");
                continue;
            }
            target = &found->second.front();
        }
        for (int k = 0; k < std::max(1, slot.count); ++k) {
            std::vector<const AssetChoice*> order = fitting;
            // Another seed picks among the preferred and the style's own assets when the slot has some, so they
            // stay first.
            const auto styled = std::count_if(order.begin(), order.end(), [&](const AssetChoice* a) {
                return inFirstGroup(*a, preference, style);
            });
            const auto turnEnd = styled > 0 ? order.begin() + styled : order.end();
            if (seed != 0) {
                std::vector<std::string> ids;
                for (auto it = order.begin(); it != turnEnd; ++it) ids.push_back((*it)->id);
                const auto start = seededChoice(seed, room.id + "/" + slot.id + "/" + std::to_string(k), ids);
                if (start) std::rotate(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(*start), turnEnd);
            }
            std::vector<Item>& placed = placedBySlot[slot.id];
            if (!placed.empty()) {
                const auto same = std::find_if(order.begin(), order.end(), [&](const AssetChoice* a) { return a->id == placed.front().asset; });
                if (same != order.end()) std::rotate(order.begin(), same, same + 1);
            }
            bool done = false;
            for (const AssetChoice* asset : order) {
                std::vector<Pose> poses;
                if (slot.where == FurnishWhere::Wall || slot.where == FurnishWhere::Corner) {
                    poses = wallPoses(c, slot, asset->size, placed.empty() ? nullptr : &placed.back());
                } else if (slot.where == FurnishWhere::Centre) {
                    Pose p;
                    p.centre = c.area.label;
                    poses.push_back(p);
                } else {
                    poses = relativePoses(slot, asset->size, *target, k);
                }
                std::stable_sort(poses.begin(), poses.end(), [](const Pose& a, const Pose& b) { return a.score > b.score; });
                int tries = 0;
                for (const Pose& pose : poses) {
                    if (!passes(c, slot, asset->size, pose, slot.target)) continue;
                    if (++tries > kConfirmTries) break;
                    Item item;
                    item.id = "furnish_candidate";
                    item.asset = asset->id;
                    item.room = room.id;
                    item.x = pose.centre.x;
                    item.y = pose.centre.y;
                    item.rotation = pose.rotation;
                    item.size = asset->size;
                    if (!usable(checkItem(c.working, item))) continue;
                    item.id = "furnish_" + std::to_string(++c.counter);
                    c.working.items.push_back(item);
                    const Polygon box = footprintAt(pose.centre, pose.rotation, asset->size.width, asset->size.depth);
                    c.footprints.push_back(box);
                    c.footprintOwner.push_back(slot.id);
                    if (slot.frontClearance > 0.0 || slot.sideClearance > 0.0) {
                        c.clearances.push_back(clearanceBox(pose.centre, pose.rotation, asset->size, slot.frontClearance, slot.sideClearance));
                        c.clearanceOwner.push_back(slot.id);
                    }
                    Item result = item;
                    result.id.clear();
                    placed.push_back(result);
                    plan.items.push_back({slot.id, result});
                    done = true;
                    break;
                }
                if (done) break;
            }
            if (!done) {
                skip(k == 0 ? "No place in the room fits the " + slot.id + " with its free space." :
                              "No place is left for another " + slot.id + ".");
                break;
            }
        }
    }
    return plan;
}

}
