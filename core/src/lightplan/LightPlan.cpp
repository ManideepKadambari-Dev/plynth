#include "plynth/core/LightPlan.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/IesProfiles.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"

#include "NamedRegistry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace plynth {

namespace {

// The registry, made on first use so registrars in other files may run first.
detail::NamedRegistry<LightPlanRule>& registry()
{
    static detail::NamedRegistry<LightPlanRule> instance;
    return instance;
}

// Two lights closer than this are taken as the same place, so the second is left out.
constexpr double kMinLightGap = 0.4;
// A wall light is placed only where a wall face is this close to the place asked for.
constexpr double kWallReach = 0.6;
// Pendants stop this far under the ceiling at least.
constexpr double kPendantCeilingGap = 0.3;
// A floor lamp, bollard or uplight is moved this far back from its item's front.
constexpr double kFloorLampBack = 0.2;
// An island is a kitchen unit whose back is this far from every wall face.
constexpr double kIslandWallGap = 0.3;

// A rotation in degrees from 0 up to 360 for a front direction on the plan (Items.h frontOf the other way round).
double rotationFacing(Vec2 front)
{
    double degrees = std::atan2(-front.x, front.y) * 180.0 / std::numbers::pi;
    if (degrees < 0.0) degrees += 360.0;
    if (degrees >= 360.0) degrees -= 360.0;
    return degrees;
}

// The front direction of a rotation in degrees.
Vec2 frontAt(double rotation)
{
    const double r = rotation * std::numbers::pi / 180.0;
    return {-std::sin(r), std::cos(r)};
}

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 scaled(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double length(Vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

// A unit vector, or zero for a zero one.
Vec2 unit(Vec2 a)
{
    const double l = length(a);
    return l > 1e-12 ? Vec2{a.x / l, a.y / l} : Vec2{};
}

// One straight piece of a room's wall faces, with the direction into the room.
struct Face {
    Vec2 a;
    Vec2 b;
    Vec2 inward;
};

// The closest place on any face to a position.
struct OnFace {
    bool found = false;
    Vec2 at;
    Vec2 inward;
    double distance = 0.0;
};

// The faces of the outer ring of a room's floor area, each with its inward direction.
std::vector<Face> facesOf(const RoomShape& shape)
{
    std::vector<Face> out;
    const std::vector<Vec2>* outer = nullptr;
    double largest = 0.0;
    for (const std::vector<Vec2>& ring : shape.floorArea) {
        const double a = signedArea(ring);
        if (a > largest) {
            largest = a;
            outer = &ring;
        }
    }
    if (!outer || outer->size() < 3) return out;
    const std::vector<Vec2>& ring = *outer;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        const Vec2 along = unit(sub(b, a));
        if (length(sub(b, a)) < 1e-6) continue;
        Vec2 normal = rightOf(along);
        const Vec2 middle = scaled(add(a, b), 0.5);
        if (!insidePolygon(add(middle, scaled(normal, 0.05)), ring)) normal = scaled(normal, -1.0);
        out.push_back({a, b, normal});
    }
    return out;
}

// The closest face to a position.
OnFace nearestFace(const std::vector<Face>& faces, Vec2 position)
{
    OnFace best;
    for (const Face& face : faces) {
        const SegmentProjection p = projectOntoSegment(position, face.a, face.b);
        if (!best.found || p.distance < best.distance) {
            best = {true, p.position, face.inward, p.distance};
        }
    }
    return best;
}

// The jambs of the openings on a floor, as segments on their wall's centre line with half the wall's thickness.
struct OpeningGap {
    Vec2 start;
    Vec2 end;
    double halfThickness = 0.0;
    OpeningType type = OpeningType::Door;
    Id wall;
};

std::vector<OpeningGap> openingGaps(const Floor& floor)
{
    std::vector<OpeningGap> out;
    for (const Opening& opening : floor.openings) {
        const OpeningPlacement p = openingPlacement(floor, opening);
        if (!p.valid) continue;
        out.push_back({p.start, p.end, p.thickness / 2.0, opening.type, opening.wall});
    }
    return out;
}

// Says whether a place on a wall face is clear of every door and window by kOpeningClearance.
bool clearOfOpenings(const std::vector<OpeningGap>& gaps, Vec2 at)
{
    for (const OpeningGap& gap : gaps) {
        const SegmentProjection p = projectOntoSegment(at, gap.start, gap.end);
        if (p.distance < gap.halfThickness + kOpeningClearance) return false;
    }
    return true;
}

// The ground floor: the one the plan names, else the first at or above ground level.
const Floor* groundFloor(const Plan& plan)
{
    if (plan.groundFloor) {
        if (const Floor* f = findFloor(plan, *plan.groundFloor)) return f;
    }
    const std::vector<double> levels = floorElevations(plan);
    for (std::size_t i = 0; i < plan.floors.size() && i < levels.size(); ++i) {
        if (levels[i] > -1e-6) return &plan.floors[i];
    }
    return plan.floors.empty() ? nullptr : &plan.floors.front();
}

// Says whether a tag list holds a tag.
bool hasTag(const std::vector<std::string>& tags, std::string_view tag)
{
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

}

// The work of one room: what rules see through RoomLighting.
struct RoomLighting::Data {
    const Plan* plan = nullptr;
    const Floor* floor = nullptr;
    const Room* room = nullptr; // null for the outside
    const LightPlanInputs* inputs = nullptr;
    RoomShape shape;
    std::vector<Face> faces;
    std::vector<OpeningGap> gaps;
    double ceiling = kDefaultCeilingHeight; // the room's own ceiling height
    bool daylight = false;
    bool outside = false;
    double kelvin = 2700.0;
    std::optional<std::string> style;
    std::vector<LightMarker> lights;

    // The items of the room with the categories asked for.
    std::vector<const Item*> itemsOf(const std::vector<std::string>& categories) const
    {
        std::vector<const Item*> out;
        if (!room || !inputs || !inputs->categoriesOf) return out;
        for (const Item& item : floor->items) {
            if (item.room != room->id || item.asset.empty()) continue;
            const std::vector<std::string> have = inputs->categoriesOf(item.asset);
            const bool wanted = std::any_of(categories.begin(), categories.end(),
                                            [&](const std::string& c) { return hasTag(have, c); });
            if (wanted) out.push_back(&item);
        }
        return out;
    }

    // Adds one light of a fixture at a place, unless another light of the room is already there. z is clamped to the
    // floor's ceiling height.
    void place(const LightFixtureType& type, Vec2 at, double z, double rotation, LightRole role, double lumens)
    {
        for (const LightMarker& other : lights) {
            if (length(sub({other.x, other.y}, at)) < kMinLightGap && std::abs(other.z - z) < kMinLightGap) return;
        }
        LightMarker light;
        light.kind = type.kind();
        if (room) light.room = room->id;
        light.x = at.x;
        light.y = at.y;
        light.z = std::clamp(z, 0.0, floor->ceilingHeight);
        light.fixture = std::string(type.id());
        light.role = role;
        light.rotation = rotation;
        light.lumens = std::clamp(lumens, 0.0, kMaxPlannedLumens);
        light.kelvin = kelvin;
        if (!type.iesProfile().empty()) light.ies = std::string(type.iesProfile());
        for (std::string_view scene : kLightScenes) {
            light.scenes.push_back({std::string(scene), defaultSceneLevel(role, scene, daylight, outside)});
        }
        light.asset = chooseLamp(inputs ? inputs->lamps : std::vector<AssetChoice>{}, type.id(), style);
        light.planned = true;
        lights.push_back(std::move(light));
    }

    // The height a standing fixture's light is at: the middle of its first glowing piece, else its top.
    static double standingHeight(const LightFixtureType& type)
    {
        double top = 0.0;
        for (const FixturePiece& piece : type.pieces()) {
            if (piece.glows) return (piece.bottom + piece.top) / 2.0;
            top = std::max(top, piece.top);
        }
        return top;
    }
};

RoomLighting::RoomLighting(Data& data) : data_(data) {}

double RoomLighting::area() const { return data_.shape.area; }
double RoomLighting::ceilingHeight() const { return data_.ceiling; }
bool RoomLighting::daylight() const { return data_.daylight; }

// Spreads a grid evenly between the walls at the spacing the ceiling height gives, keeps the places inside the floor
// area, and shares the lumens the room needs between them.
void RoomLighting::addMainGrid(std::string_view fixture, double lux, std::string_view smallFixture)
{
    if (!smallFixture.empty() && area() <= kSmallRoomArea) {
        addCentre(smallFixture, lux, LightRole::Main);
        return;
    }
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type || data_.shape.floorArea.empty()) return;
    const double spacing = std::clamp(ceilingHeight() * kDownlightSpacingShare, kMinDownlightSpacing, kMaxDownlightSpacing);
    const double offset = std::clamp(spacing * kDownlightWallShare, kMinDownlightWallOffset, kMaxDownlightWallOffset);
    Vec2 low{1e18, 1e18};
    Vec2 high{-1e18, -1e18};
    for (const Face& face : data_.faces) {
        for (Vec2 p : {face.a, face.b}) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y)};
        }
    }
    if (data_.faces.empty()) return;
    // The places along one side: evenly from offset to the far offset, or the middle for a narrow room.
    const auto along = [&](double from, double to) {
        std::vector<double> out;
        const double span = to - from - 2.0 * offset;
        if (span <= 0.0) {
            out.push_back((from + to) / 2.0);
            return out;
        }
        const int count = static_cast<int>(std::round(span / spacing)) + 1;
        for (int i = 0; i < count; ++i) out.push_back(count == 1 ? (from + to) / 2.0 : from + offset + span * i / (count - 1));
        return out;
    };
    std::vector<Vec2> places;
    for (double y : along(low.y, high.y)) {
        for (double x : along(low.x, high.x)) {
            const Vec2 p{x, y};
            const OnFace face = nearestFace(data_.faces, p);
            bool inside = false;
            for (const std::vector<Vec2>& ring : data_.shape.floorArea) {
                if (signedArea(ring) > 0.0 && insidePolygon(p, ring)) inside = true;
            }
            for (const std::vector<Vec2>& ring : data_.shape.floorArea) {
                if (signedArea(ring) < 0.0 && insidePolygon(p, ring)) inside = false;
            }
            if (inside && face.distance >= std::min(offset, kMinDownlightWallOffset) * 0.9) places.push_back(p);
        }
    }
    if (places.empty()) places.push_back(data_.shape.labelPoint);
    if (places.size() > static_cast<std::size_t>(kMaxPlannedPerLayer)) places.resize(kMaxPlannedPerLayer);
    const double each = std::clamp(lux * area() / kLightUtilisation / static_cast<double>(places.size()), kMinMainLumens, kMaxMainLumens);
    for (Vec2 p : places) data_.place(*type, p, data_.floor->ceilingHeight, 0.0, LightRole::Main, each);
}

// One fixture in the middle of the floor area.
void RoomLighting::addCentre(std::string_view fixture, double lux, LightRole role)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    const double lumens = std::clamp(lux * area() / kLightUtilisation, kMinMainLumens, 2.0 * kMaxMainLumens);
    data_.place(*type, data_.shape.labelPoint, data_.floor->ceilingHeight, 0.0, role, lumens);
}

// Pendants along the longer side of each table or island, their shades kPendantAboveTable over its top.
void RoomLighting::addPendantsOver(const std::vector<std::string>& categories, std::string_view fixture)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    const bool islandsOnly = std::find(categories.begin(), categories.end(), "kitchen_unit") != categories.end();
    for (const Item* item : data_.itemsOf(categories)) {
        const Vec2 centre{item->x, item->y};
        const Vec2 front = frontAt(item->rotation);
        const bool island = nearestFace(data_.faces, add(centre, scaled(front, -item->size.depth / 2.0))).distance > kIslandWallGap;
        const bool isTable = std::find(categories.begin(), categories.end(), "table") != categories.end() &&
                             data_.inputs && data_.inputs->categoriesOf &&
                             hasTag(data_.inputs->categoriesOf(item->asset), "table");
        if (islandsOnly && !isTable && !island) continue;
        const bool wide = item->size.width >= item->size.depth;
        const Vec2 axis = wide ? rightOf(front) : front;
        const double lengthOf = wide ? item->size.width : item->size.depth;
        const int count = lengthOf < 1.5 ? 1 : lengthOf < 2.4 ? 2 : kMaxPendantsPerItem;
        const double usable = std::max(0.0, lengthOf - 2.0 * kPendantEndClearance);
        const double gap = count > 1 ? std::min(kPendantSpacing, usable / (count - 1)) : 0.0;
        const double top = item->z + (item->size.height > 0.0 ? item->size.height : kTableHeight);
        const double raise = kPendantRaise * std::max(0.0, (ceilingHeight() - kPendantBaseCeiling) / 0.3);
        const double z = std::min(top + kPendantAboveTable + raise, data_.floor->ceilingHeight - kPendantCeilingGap);
        for (int i = 0; i < count; ++i) {
            const double t = (i - (count - 1) / 2.0) * gap;
            data_.place(*type, add(centre, scaled(axis, t)), z, item->rotation, LightRole::Task, type->lumens());
        }
    }
}

// A wall light each side of the back of each item, out past its sides.
void RoomLighting::addBesideHead(const std::vector<std::string>& categories, std::string_view fixture, double height)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    for (const Item* item : data_.itemsOf(categories)) {
        const Vec2 front = frontAt(item->rotation);
        const Vec2 back = add(Vec2{item->x, item->y}, scaled(front, -item->size.depth / 2.0));
        for (double side : {-1.0, 1.0}) {
            const Vec2 want = add(back, scaled(rightOf(front), side * (item->size.width / 2.0 + kBedsideLightOut)));
            const OnFace face = nearestFace(data_.faces, want);
            if (!face.found || face.distance > kWallReach || !clearOfOpenings(data_.gaps, face.at)) continue;
            data_.place(*type, face.at, height, rotationFacing(face.inward), LightRole::Task, type->lumens());
        }
    }
}

// A wall light either side of each item, gap apart, on the wall behind it.
void RoomLighting::addFlanking(const std::vector<std::string>& categories, std::string_view fixture, double height, double gap)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    for (const Item* item : data_.itemsOf(categories)) {
        const Vec2 front = frontAt(item->rotation);
        const Vec2 back = add(Vec2{item->x, item->y}, scaled(front, -item->size.depth / 2.0));
        for (double side : {-1.0, 1.0}) {
            const Vec2 want = add(back, scaled(rightOf(front), side * gap / 2.0));
            const OnFace face = nearestFace(data_.faces, want);
            if (!face.found || face.distance > kWallReach || !clearOfOpenings(data_.gaps, face.at)) continue;
            data_.place(*type, face.at, height, rotationFacing(face.inward), LightRole::Task, type->lumens());
        }
    }
}

// A wall light over the middle of each item against a wall.
void RoomLighting::addAbove(const std::vector<std::string>& categories, std::string_view fixture, double height)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    int placed = 0;
    for (const Item* item : data_.itemsOf(categories)) {
        if (placed >= kMaxPlannedPerLayer) break;
        const Vec2 front = frontAt(item->rotation);
        const Vec2 back = add(Vec2{item->x, item->y}, scaled(front, -item->size.depth / 2.0));
        const OnFace face = nearestFace(data_.faces, back);
        if (!face.found || face.distance > kWallReach || !clearOfOpenings(data_.gaps, face.at)) continue;
        data_.place(*type, face.at, height, rotationFacing(face.inward), LightRole::Task, type->lumens());
        ++placed;
    }
}

// A standing light beside each item, to its right and a little behind its front.
void RoomLighting::addBeside(const std::vector<std::string>& categories, std::string_view fixture)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    for (const Item* item : data_.itemsOf(categories)) {
        const Vec2 front = frontAt(item->rotation);
        const Vec2 at = add(add(Vec2{item->x, item->y}, scaled(rightOf(front), item->size.width / 2.0 + kFloorLampOut)),
                            scaled(front, -std::max(0.0, item->size.depth / 2.0 - kFloorLampBack)));
        const OnFace face = nearestFace(data_.faces, at);
        if (!face.found || face.distance < 0.15 || roomAt(*data_.floor, at) != data_.room->id) continue;
        data_.place(*type, at, Data::standingHeight(*type), item->rotation, LightRole::Task, type->lumens());
    }
}

// A ceiling fixture over the middle of each item.
void RoomLighting::addOver(const std::vector<std::string>& categories, std::string_view fixture, LightRole role)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    for (const Item* item : data_.itemsOf(categories)) {
        data_.place(*type, {item->x, item->y}, data_.floor->ceilingHeight, item->rotation, role, type->lumens());
    }
}

// A ceiling spot out in front of each item, turned to face it.
void RoomLighting::addAimedAt(const std::vector<std::string>& categories, std::string_view fixture)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type) return;
    for (const Item* item : data_.itemsOf(categories)) {
        const Vec2 front = frontAt(item->rotation);
        const Vec2 at = add(Vec2{item->x, item->y}, scaled(front, item->size.depth / 2.0 + kAccentSpotOut));
        if (roomAt(*data_.floor, at) != data_.room->id) continue;
        data_.place(*type, at, data_.floor->ceilingHeight, rotationFacing(scaled(front, -1.0)), LightRole::Accent, type->lumens());
    }
}

// Lights along every face long enough, spaced evenly, clear of corners, doors and windows.
void RoomLighting::addAlongWalls(std::string_view fixture, double height, double spacing, LightRole role)
{
    const LightFixtureType* type = findLightFixture(fixture);
    if (!type || spacing <= 0.0) return;
    int placed = 0;
    for (const Face& face : data_.faces) {
        const double len = length(sub(face.b, face.a));
        const double usable = len - 2.0 * kCornerClearance;
        if (usable < 0.0) continue;
        const int count = static_cast<int>(std::floor(usable / spacing)) + 1;
        const Vec2 along = unit(sub(face.b, face.a));
        const double first = kCornerClearance + (usable - (count - 1) * spacing) / 2.0;
        for (int i = 0; i < count && placed < kMaxPlannedPerLayer; ++i) {
            const Vec2 at = add(face.a, scaled(along, first + i * spacing));
            if (!clearOfOpenings(data_.gaps, at)) continue;
            data_.place(*type, at, height, rotationFacing(face.inward), role, type->lumens());
            ++placed;
        }
    }
}

bool isLightScene(std::string_view name)
{
    return std::find(kLightScenes.begin(), kLightScenes.end(), name) != kLightScenes.end();
}

// The level of a role in a scene, by the layered plan of the header.
double defaultSceneLevel(LightRole role, std::string_view scene, bool daylight, bool outside)
{
    if (outside) {
        if (scene == "day") return 0.0;
        if (scene == "evening") return 1.0;
        return role == LightRole::Main ? 0.3 : 0.15;
    }
    if (scene == "day") return role == LightRole::Main && !daylight ? 1.0 : 0.0;
    if (scene == "evening") return role == LightRole::Main ? 0.6 : 1.0;
    return role == LightRole::Accent ? 0.2 : 0.0;
}

// The light's own level in a scene.
double sceneLevelIn(const std::optional<std::string>& scene, const LightMarker& light)
{
    if (!scene) return 1.0;
    for (const SceneLevel& s : light.scenes) {
        if (s.scene == *scene) return std::clamp(s.level, 0.0, 1.0);
    }
    return 1.0;
}

double sceneLevelOf(const Plan& plan, const LightMarker& light)
{
    return sceneLevelIn(plan.lightScene, light);
}

// Caps the colour temperature for the evening and the night.
double sceneKelvin(std::string_view scene, double kelvin)
{
    if (scene == "evening") return std::min(kelvin, kEveningKelvin);
    if (scene == "night") return std::min(kelvin, kNightKelvin);
    return kelvin;
}

// The colour of a black body of a temperature (the fit published by Tanner Helland), as display colour with the
// largest channel 1, the way Plynth's warm white is given.
std::array<double, 3> kelvinColour(double kelvin)
{
    const double t = std::clamp(kelvin, kMinKelvin, kMaxKelvin) / 100.0;
    double r = 255.0;
    double g = 0.0;
    double b = 255.0;
    if (t > 66.0) {
        r = 329.698727446 * std::pow(t - 60.0, -0.1332047592);
        g = 288.1221695283 * std::pow(t - 60.0, -0.0755148492);
    } else {
        g = 99.4708025861 * std::log(t) - 161.1195681661;
    }
    if (t < 66.0) b = t <= 19.0 ? 0.0 : 138.5177312231 * std::log(t - 10.0) - 305.0447927307;
    std::array<double, 3> out{std::clamp(r, 0.0, 255.0), std::clamp(g, 0.0, 255.0), std::clamp(b, 0.0, 255.0)};
    const double top = std::max({out[0], out[1], out[2], 1.0});
    for (double& c : out) c = std::round(c / top * 1000.0) / 1000.0;
    return out;
}

// The lumens and colour of a marker in the plan's scene.
MarkerShine markerShine(const Plan& plan, const LightMarker& light, double roomArea)
{
    MarkerShine out;
    out.level = sceneLevelOf(plan, light);
    out.lumens = (light.lumens ? *light.lumens : markerLumens(light.kind, roomArea)) * out.level;
    if (light.kelvin) out.colour = kelvinColour(sceneKelvin(plan.lightScene ? *plan.lightScene : std::string(), *light.kelvin));
    return out;
}

// Checks the format 18 fields.
Status checkLightPlanFields(const LightMarker& light, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (light.fixture && !detail::isRegistryId(*light.fixture)) return bad("The light fixture must be a lower case name.", "fixture");
    if (!std::isfinite(light.rotation) || light.rotation < 0.0 || light.rotation >= 360.0) {
        return bad("The light rotation must be from 0 up to 360 degrees.", "rotation");
    }
    if (light.lumens && (!std::isfinite(*light.lumens) || *light.lumens < 0.0 || *light.lumens > kMaxPlannedLumens)) {
        return bad("The light lumens must be from 0 to 100000.", "lumens");
    }
    if (light.kelvin && (!std::isfinite(*light.kelvin) || *light.kelvin < kMinKelvin || *light.kelvin > kMaxKelvin)) {
        return bad("The light colour temperature must be from 1000 to 12000 kelvin.", "kelvin");
    }
    if (light.ies && !isIesName(*light.ies)) return bad("The IES profile must be a lower case name.", "ies");
    for (std::size_t i = 0; i < light.scenes.size(); ++i) {
        const SceneLevel& s = light.scenes[i];
        if (!isLightScene(s.scene)) return bad("The light scene \"" + s.scene + "\" is not day, evening or night.", "scenes");
        if (!std::isfinite(s.level) || s.level < 0.0 || s.level > 1.0) return bad("A light scene level must be from 0 to 1.", "scenes");
        if (i > 0 && !(light.scenes[i - 1].scene < s.scene)) return bad("The light scenes must be sorted and each listed once.", "scenes");
    }
    return {};
}

bool registerLightPlanRule(std::unique_ptr<LightPlanRule> rule)
{
    return registry().add(std::move(rule));
}

LightPlanRuleRegistrar::LightPlanRuleRegistrar(std::unique_ptr<LightPlanRule> rule)
{
    registerLightPlanRule(std::move(rule));
}

const LightPlanRule* findLightPlanRule(std::string_view id)
{
    return registry().find(id);
}

// The first rule in order that names the type, else "other".
const LightPlanRule* lightPlanRuleFor(const std::optional<std::string>& roomType)
{
    if (roomType) {
        for (const LightPlanRule* rule : allLightPlanRules()) {
            const std::vector<std::string> types = rule->roomTypes();
            if (std::find(types.begin(), types.end(), *roomType) != types.end()) return rule;
        }
    }
    return findLightPlanRule("other");
}

std::vector<const LightPlanRule*> allLightPlanRules()
{
    return registry().all();
}

// A lamp tagged with the fixture, the first by id that also has the style tag when one does.
std::optional<std::string> chooseLamp(const std::vector<AssetChoice>& lamps, std::string_view fixture,
                                      const std::optional<std::string>& style)
{
    const AssetChoice* first = nullptr;
    for (const AssetChoice& lamp : lamps) {
        if (!hasTag(lamp.categories, "lamp") || !hasTag(lamp.tags, fixture)) continue;
        if (style && hasTag(lamp.tags, *style)) return lamp.id;
        if (!first) first = &lamp;
    }
    if (first) return first->id;
    return std::nullopt;
}

namespace {

// Plans one room by its rule.
PlannedRoomLights planRoom(const Plan& plan, const Floor& floor, const Room& room, const LightPlanInputs& inputs)
{
    PlannedRoomLights out;
    out.floor = floor.id;
    out.room = room.id;
    const LightPlanRule* rule = lightPlanRuleFor(room.type);
    if (!rule) return out;
    out.rule = std::string(rule->id());
    RoomLighting::Data data;
    data.plan = &plan;
    data.floor = &floor;
    data.room = &room;
    data.inputs = &inputs;
    data.shape = roomShape(floor, room);
    if (!data.shape.closed) return out;
    data.faces = facesOf(data.shape);
    data.gaps = openingGaps(floor);
    data.ceiling = room.ceilingHeight ? *room.ceilingHeight : floor.ceilingHeight;
    data.kelvin = rule->kelvin();
    data.style = room.interiorStyle ? room.interiorStyle : plan.interiorStyle;
    for (const Opening& opening : floor.openings) {
        if (opening.type == OpeningType::Window && std::find(room.walls.begin(), room.walls.end(), opening.wall) != room.walls.end()) {
            data.daylight = true;
        }
    }
    RoomLighting lighting(data);
    rule->place(lighting);
    out.lights = std::move(data.lights);
    return out;
}

// Plans the outside of the ground floor: entrance lights beside outer doors, uplights along the outer walls and
// bollards along the site's paths.
PlannedRoomLights planOutside(const Plan& plan, const Floor& floor, const LightPlanInputs& inputs)
{
    PlannedRoomLights out;
    out.floor = floor.id;
    out.rule = "outside";
    RoomLighting::Data data;
    data.plan = &plan;
    data.floor = &floor;
    data.inputs = &inputs;
    data.outside = true;
    data.kelvin = kOutsideKelvin;
    data.style = plan.interiorStyle;
    data.gaps = openingGaps(floor);
    const LightFixtureType* entrance = findLightFixture("entrance_light");
    const LightFixtureType* uplight = findLightFixture("facade_uplight");
    const LightFixtureType* bollard = findLightFixture("bollard");
    // The side of a wall that is outside: +1 for its right, -1 for its left, 0 when both or neither are in rooms.
    const auto outerSide = [&](Vec2 at, Vec2 tangent, double half) {
        const Vec2 right = rightOf(tangent);
        const bool rightIn = !roomAt(floor, add(at, scaled(right, half + 0.3))).empty();
        const bool leftIn = !roomAt(floor, add(at, scaled(right, -(half + 0.3)))).empty();
        if (rightIn == leftIn) return 0.0;
        return rightIn ? -1.0 : 1.0;
    };
    if (entrance) {
        for (const Opening& opening : floor.openings) {
            if (opening.type != OpeningType::Door) continue;
            const OpeningPlacement p = openingPlacement(floor, opening);
            if (!p.valid) continue;
            const Vec2 tangent = unit(sub(p.end, p.start));
            const double side = outerSide(p.centre, tangent, p.thickness / 2.0);
            if (side == 0.0) continue;
            const Vec2 outward = scaled(rightOf(tangent), side);
            for (double end : {-1.0, 1.0}) {
                const Vec2 jamb = end < 0.0 ? p.start : p.end;
                const Vec2 at = add(add(jamb, scaled(tangent, end * kEntranceLightOut)), scaled(outward, p.thickness / 2.0));
                data.place(*entrance, at, kEntranceLightHeight, rotationFacing(outward), LightRole::Main, entrance->lumens());
            }
        }
    }
    if (uplight) {
        int placed = 0;
        for (const Wall& wall : floor.walls) {
            const Point* a = findPoint(floor, wall.from);
            const Point* b = findPoint(floor, wall.to);
            if (!a || !b || wall.bulge != 0.0) continue;
            const Vec2 pa = positionOf(*a);
            const Vec2 pb = positionOf(*b);
            const double len = length(sub(pb, pa));
            if (len < 2.0 * kCornerClearance) continue;
            const Vec2 tangent = unit(sub(pb, pa));
            const double side = outerSide(scaled(add(pa, pb), 0.5), tangent, wall.thickness / 2.0);
            if (side == 0.0) continue;
            const Vec2 outward = scaled(rightOf(tangent), side);
            const double usable = len - 2.0 * kCornerClearance;
            const int count = static_cast<int>(std::floor(usable / kFacadeUplightSpacing)) + 1;
            const double first = kCornerClearance + (usable - (count - 1) * kFacadeUplightSpacing) / 2.0;
            for (int i = 0; i < count && placed < kMaxPlannedPerLayer; ++i) {
                const Vec2 onLine = add(pa, scaled(tangent, first + i * kFacadeUplightSpacing));
                if (!clearOfOpenings(data.gaps, onLine)) continue;
                const Vec2 at = add(onLine, scaled(outward, wall.thickness / 2.0 + kFacadeUplightOut));
                data.place(*uplight, at, RoomLighting::Data::standingHeight(*uplight), rotationFacing(scaled(outward, -1.0)),
                           LightRole::Accent, uplight->lumens());
                ++placed;
            }
        }
    }
    if (bollard) {
        int placed = 0;
        for (const SiteSurface& surface : plan.site.surfaces) {
            if (surface.kind != SiteSurfaceKind::Path || surface.outline.size() < 3) continue;
            std::vector<Vec2> ring;
            for (const PlanXY& p : surface.outline) ring.push_back({p.x, p.y});
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const Vec2 a = ring[i];
                const Vec2 b = ring[(i + 1) % ring.size()];
                const double len = length(sub(b, a));
                if (len < kBollardSpacing) continue;
                const Vec2 tangent = unit(sub(b, a));
                Vec2 outward = rightOf(tangent);
                const Vec2 middle = scaled(add(a, b), 0.5);
                if (insidePolygon(add(middle, scaled(outward, 0.05)), ring)) outward = scaled(outward, -1.0);
                const int count = static_cast<int>(std::floor(len / kBollardSpacing));
                const double first = (len - (count - 1) * kBollardSpacing) / 2.0;
                for (int k = 0; k < count && placed < kMaxPlannedPerLayer; ++k) {
                    const Vec2 at = add(add(a, scaled(tangent, first + k * kBollardSpacing)), scaled(outward, kBollardSetback));
                    if (!roomAt(floor, at).empty()) continue;
                    data.place(*bollard, at, RoomLighting::Data::standingHeight(*bollard), rotationFacing(scaled(outward, -1.0)),
                               LightRole::Accent, bollard->lumens());
                    ++placed;
                }
            }
        }
    }
    out.lights = std::move(data.lights);
    return out;
}

}

// Plans the rooms of the scope, then the outside of the ground floor when the scope holds it.
LightPlanResult planLighting(const Plan& plan, const LightPlanScope& scope, const LightPlanInputs& inputs)
{
    LightPlanResult result;
    std::vector<const Floor*> floors;
    if (scope.room) {
        const Floor* floor = findFloorContaining(plan, *scope.room);
        if (!floor || !findRoom(*floor, *scope.room) || (scope.floor && floor->id != *scope.floor)) {
            result.status = fail(ErrorCode::NotFound, "There is no room " + *scope.room + ".");
            return result;
        }
        RoomShapeScope shapes(*floor);
        result.rooms.push_back(planRoom(plan, *floor, *findRoom(*floor, *scope.room), inputs));
        return result;
    }
    if (scope.floor) {
        const Floor* floor = findFloor(plan, *scope.floor);
        if (!floor) {
            result.status = fail(ErrorCode::NotFound, "There is no floor " + *scope.floor + ".");
            return result;
        }
        floors.push_back(floor);
    } else {
        for (const Floor& floor : plan.floors) floors.push_back(&floor);
    }
    const Floor* ground = groundFloor(plan);
    for (const Floor* floor : floors) {
        RoomShapeScope shapes(*floor);
        for (const Room& room : floor->rooms) result.rooms.push_back(planRoom(plan, *floor, room, inputs));
        if (inputs.outside && floor == ground) result.rooms.push_back(planOutside(plan, *floor, inputs));
    }
    return result;
}

}
