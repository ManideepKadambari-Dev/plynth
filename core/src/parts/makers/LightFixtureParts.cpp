#include "plynth/core/BuildFinish.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/LightFixtures.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/LightPlan.h"
#include "plynth/core/Rooms.h"

#include "ceilings/CeilingShapes.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace plynth {

namespace {

// The slot of the glowing pieces. The build gives it the glow of the lights (blender/plynth/building/materials.py).
constexpr std::string_view kBulbSlot = "Light_Bulb";
// The corners of a round piece.
constexpr int kRoundCorners = 16;
// A hanging fixture's cable.
constexpr double kCableWidth = 0.01;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    std::replace(out.begin(), out.end(), '-', '_');
    return out;
}

// A warning about a light.
BuildProblem lightProblem(const PartInput& input, std::string code, std::string message, const Id& light)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = input.floor->id;
    p.object = light;
    p.step = std::string(kCheckStep);
    return p;
}

// Twice the area of a ring in world X and Y, positive when it runs anticlockwise.
double turning(const std::vector<Vec2>& ring)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum;
}

// The world frame of a fixture: its mount point and its side and front directions in world X and Y.
struct Frame {
    Vec3 anchor;
    Vec2 side;
    Vec2 front;

    // A point of the fixture's own frame in the world.
    Vec3 at(double side_, double forward, double z) const
    {
        return {anchor.x + side.x * side_ + front.x * forward, anchor.y + side.y * side_ + front.y * forward, anchor.z + z};
    }
};

// The outline of a piece in world X and Y, anticlockwise.
std::vector<Vec2> outlineOf(const Frame& frame, const FixturePiece& piece)
{
    std::vector<Vec2> ring;
    const Vec3 c = frame.at(piece.side, piece.forward, 0.0);
    if (piece.round) {
        const double r = piece.width / 2.0;
        for (int i = 0; i < kRoundCorners; ++i) {
            const double t = 2.0 * std::numbers::pi * i / kRoundCorners;
            ring.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)});
        }
    } else {
        const double w = piece.width / 2.0;
        const double d = piece.depth / 2.0;
        for (const auto& [u, v] : {std::pair{-w, -d}, std::pair{w, -d}, std::pair{w, d}, std::pair{-w, d}}) {
            ring.push_back({c.x + frame.side.x * u + frame.front.x * v, c.y + frame.side.y * u + frame.front.y * v});
        }
    }
    if (turning(ring) < 0.0) std::reverse(ring.begin(), ring.end());
    return ring;
}

// Builds Plynth's body of every light marker that has a fixture, unless a lamp asset stands in for it, and gives each
// fixture's light as a spot light: shaped by its type, as bright as its lumens at its level in the plan's light scene,
// coloured by its colour temperature, with its IES profile.
class LightFixtureMaker final : public PartMaker {
public:
    std::string_view id() const override { return "light_fixtures"; }
    int order() const override { return 47; }
    std::vector<std::string> kinds() const override { return {"light_fixture"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // Listed only when a light has a fixture, so other plans keep their export job.
    bool listedFor(const Project& project) const override
    {
        return std::any_of(project.plan.floors.begin(), project.plan.floors.end(), [](const Floor& floor) {
            return std::any_of(floor.lights.begin(), floor.lights.end(), [](const LightMarker& l) { return l.fixture.has_value(); });
        });
    }

    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const Plan& plan = input.project->plan;
        const double level = (*input.levels)[input.floorIndex];
        for (const LightMarker& marker : floor.lights) {
            if (!marker.fixture) continue;
            const LightFixtureType* type = findLightFixture(*marker.fixture);
            if (!type) {
                out.problems.push_back(lightProblem(input, "light_fixture_unknown",
                                                    "The light " + marker.id + " has the fixture " + *marker.fixture +
                                                        ", which Plynth does not know, so it is left out.",
                                                    marker.id));
                continue;
            }
            const Room* room = marker.room ? findRoom(floor, *marker.room) : nullptr;
            const Vec3 place = lightMarkerPosition(floor, marker, level);
            const double ceiling = room ? level + ceilings::roomUnderside(floor, *room).at({marker.x, marker.y})
                                        : level + floor.ceilingHeight;
            // The fixture's front on the plan as an item's (Items.h), its side to its own right, both turned to the world.
            const double turn = marker.rotation * std::numbers::pi / 180.0;
            const Vec2 planFront{-std::sin(turn), std::cos(turn)};
            const Vec2 front = planToWorld(planFront);
            Frame frame{place, planToWorld(rightOf(planFront)), front};
            switch (type->mount()) {
            case FixtureMount::Ceiling: frame.anchor.z = ceiling; break;
            case FixtureMount::Hanging:
            case FixtureMount::Wall: break;
            case FixtureMount::Standing: frame.anchor.z = place.z - marker.z; break;
            }
            const bool own = !standsIn(input, marker);
            if (own) out.parts.push_back(makePart(floor, marker, *type, frame, ceiling));
            const MarkerShine shine = markerShine(plan, marker, room ? roomShape(floor, *room).area : 0.0);
            if (shine.level <= 0.0) continue;
            SpotLight spot;
            spot.id = marker.id;
            const std::array<double, 3> offset = type->lightOffset();
            if (!own) spot.position = place;
            else if (type->mount() == FixtureMount::Standing) spot.position = frame.at(offset[0], offset[1], marker.z + offset[2]);
            else spot.position = frame.at(offset[0], offset[1], offset[2]);
            spot.type = std::string(type->lightType());
            switch (type->beam()) {
            case FixtureBeam::Down: spot.facing = {0.0, 0.0, -1.0}; break;
            case FixtureBeam::Up: spot.facing = {0.0, 0.0, 1.0}; break;
            case FixtureBeam::Forward: spot.facing = {front.x, front.y, 0.0}; break;
            case FixtureBeam::All: spot.facing = {0.0, 0.0, -1.0}; spot.type = "point"; break;
            }
            spot.power = blenderWatts(shine.lumens);
            spot.angle = type->beamAngle();
            if (shine.colour) spot.colour = {(*shine.colour)[0], (*shine.colour)[1], (*shine.colour)[2]};
            else spot.colour = kLightColour;
            spot.width = type->rectSize()[0];
            spot.height = type->rectSize()[1];
            spot.ies = marker.ies.value_or(std::string());
            spot.iesBrightness = marker.iesBrightness;
            out.spots.push_back(std::move(spot));
        }
        return out;
    }

private:
    // Whether a usable lamp asset of the library stands in for the marker, so the build places it instead of the body.
    static bool standsIn(const PartInput& input, const LightMarker& marker)
    {
        if (!marker.asset || !input.asset) return false;
        const std::optional<PartAssetState> state = input.asset(*marker.asset);
        return state && !state->broken;
    }

    // Plynth's body of one fixture as one part, with a cable up to the ceiling for a hanging one.
    static BuildPart makePart(const Floor& floor, const LightMarker& marker, const LightFixtureType& type, const Frame& frame,
                              double ceiling)
    {
        const std::string bodySlot = partSlot("Light_Fixture", "Frame", std::nullopt).slot;
        const std::string glowSlot = partSlot(kBulbSlot, kBulbSlot, std::nullopt).slot;
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(marker.id) + "_Fixture";
        part.kind = "light_fixture";
        part.id = marker.id;
        part.bevel = false;
        part.uv = PartUv::World;
        double top = frame.anchor.z;
        for (const FixturePiece& piece : type.pieces()) {
            PartPrism prism;
            prism.outline = outlineOf(frame, piece);
            prism.bottom = frame.anchor.z + piece.bottom;
            prism.top = frame.anchor.z + piece.top;
            prism.slot = piece.glows ? glowSlot : bodySlot;
            top = std::max(top, prism.top);
            part.prisms.push_back(std::move(prism));
        }
        if (type.mount() == FixtureMount::Hanging && ceiling > top + 1e-3) {
            PartPrism cable;
            cable.outline = outlineOf(frame, FixturePiece{true, kCableWidth, kCableWidth, 0.0, 0.0, 0.0, 0.0, false});
            cable.bottom = top;
            cable.top = ceiling;
            cable.slot = bodySlot;
            part.prisms.push_back(std::move(cable));
        }
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<LightFixtureMaker>());

}

}
