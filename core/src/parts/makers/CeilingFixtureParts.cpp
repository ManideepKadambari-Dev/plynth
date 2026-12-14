#include "plynth/core/BuildParts.h"
#include "plynth/core/CeilingFixtures.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/PartAssets.h"

#include "ceilings/CeilingShapes.h"
#include "parts/PartAssetBoxes.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// The slot of the glowing face of a lamp. The build gives it the glow of the lights (blender/plynth/building/materials.py).
constexpr std::string_view kBulbSlot = "Light_Bulb";
// How wide the glowing face is next to the fixture, and how far it stands out under it.
constexpr double kLensShare = 0.7;
constexpr double kLensDepth = 0.003;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    std::replace(out.begin(), out.end(), '-', '_');
    return out;
}

// A warning about a fixture set.
BuildProblem fixtureProblem(const PartInput& input, std::string code, std::string message, const Id& set)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = input.floor->id;
    p.object = set;
    p.step = std::string(kCheckStep);
    return p;
}

// One fixture: where it is on the plan and the height of the ceiling underside it hangs from, in the world.
struct Placed {
    PlanXY at;
    double underside = 0.0;
};

// Makes the fixtures of every set: one part per set with a body under each place, hung from the false ceiling's
// underside when the room has one, an asset at each place when the set's asset fits, and a spot light under each
// fixture of a kind that lights.
class CeilingFixtureMaker final : public PartMaker {
public:
    std::string_view id() const override { return "ceiling_fixtures"; }
    int order() const override { return 46; }
    std::vector<std::string> kinds() const override { return {"ceiling_fixture"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // Listed only when a floor has fixture sets, so other plans keep their export job.
    bool listedFor(const Project& project) const override
    {
        return std::any_of(project.plan.floors.begin(), project.plan.floors.end(),
                           [](const Floor& floor) { return !floor.fixtures.empty(); });
    }

    // The fixtures of one floor, in set order.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double level = (*input.levels)[input.floorIndex];
        for (const FixtureSet& set : floor.fixtures) {
            const FixtureKind* kind = findFixtureKind(set.kind);
            if (!kind) {
                out.problems.push_back(fixtureProblem(input, "fixture_kind_unknown",
                                                      "The ceiling fixtures " + set.id + " are of the kind " + set.kind +
                                                          ", which Plynth does not know, so they are left out.",
                                                      set.id));
                continue;
            }
            const Room* room = findRoom(floor, set.room);
            if (!room) {
                out.problems.push_back(fixtureProblem(input, "fixture_room_missing",
                                                      "The ceiling fixtures " + set.id + " name the room " + set.room +
                                                          ", which is not on their floor, so they are left out.",
                                                      set.id));
                continue;
            }
            const ceilings::RoomUnderside underside = ceilings::roomUnderside(floor, *room);
            std::vector<Placed> places;
            for (const PlanXY& p : fixturePositions(floor, set)) places.push_back({p, level + underside.at({p.x, p.y})});
            if (places.empty()) continue;
            if (fixturePositionsCapped(floor, set)) {
                out.problems.push_back(fixtureProblem(input, "fixture_places_capped",
                                                      "The layout of the ceiling fixtures " + set.id + " gives more than " +
                                                          std::to_string(kMaxFixturePlaces) + " places, so only the first " +
                                                          std::to_string(kMaxFixturePlaces) +
                                                          " are built. Use a wider spacing.",
                                                      set.id));
            }
            const ItemSize size = kind->size();
            const std::size_t placedBefore = out.assets.size();
            const bool own = set.asset ? placeAsset(input, set, size, places, out) : true;
            if (own) out.parts.push_back(makePart(floor, *room, set, *kind, places));
            const std::size_t first = out.spots.size();
            if (kind->lights()) addSpots(set, *kind, places, roomShape(floor, *room).area, out);
            if (!own) moveToBulbs(input, set, placedBefore, first, out);
        }
        return out;
    }

private:
    // Tries the set's asset in a box at every fixture. Says whether Plynth's fixtures are still to be built.
    static bool placeAsset(const PartInput& input, const FixtureSet& set, const ItemSize& size,
                           const std::vector<Placed>& places, PartOutput& out)
    {
        std::vector<PartAssetTarget> boxes;
        for (const Placed& place : places) {
            const Vec2 c = planToWorld({place.at.x, place.at.y});
            PartAssetTarget box;
            box.base = {c.x, c.y, place.underside - size.height};
            box.rotationZ = ceilings::fixtureTurn(set);
            box.width = size.width;
            box.depth = size.depth;
            box.height = size.height;
            boxes.push_back(box);
        }
        return partassets::takeFit(fitPartAsset(input, set.id, "ceiling_fixture", "fixture", set.asset, PartAssetFit::Box, boxes), out);
    }

    // Plynth's fixtures of a set as one part: a body under each place, reaching up into the false ceiling when the
    // kind cuts it.
    static BuildPart makePart(const Floor& floor, const Room& room, const FixtureSet& set, const FixtureKind& kind,
                              const std::vector<Placed>& places)
    {
        const ItemSize size = kind.size();
        const bool recessed = kind.cutsFalseCeiling() && room.falseCeiling && !room.falseCeiling->asset;
        const std::string slot = partSlot("Ceiling_Fixture", "Frame", set.material).slot;
        const std::string bulbSlot = partSlot(kBulbSlot, kBulbSlot, std::nullopt).slot;
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(set.id) + "_Fixtures";
        part.kind = "ceiling_fixture";
        part.id = set.id;
        part.bevel = false;
        part.uv = PartUv::World;
        for (const Placed& place : places) {
            PartPrism body;
            body.outline = ceilings::fixtureFootprint({place.at.x, place.at.y}, size, set.rotation);
            body.bottom = place.underside - size.height;
            body.top = place.underside + (recessed ? ceilings::kFixtureRecess : 0.0);
            body.slot = slot;
            part.prisms.push_back(std::move(body));
            if (kind.lights()) {
                // The glowing face of the lamp: a thin slab under the body, in the slot that takes the light's glow.
                PartPrism lens;
                const ItemSize lensSize{size.width * kLensShare, size.depth * kLensShare, size.height};
                lens.outline = ceilings::fixtureFootprint({place.at.x, place.at.y}, lensSize, set.rotation);
                lens.bottom = place.underside - size.height - kLensDepth;
                lens.top = place.underside - size.height;
                lens.slot = bulbSlot;
                part.prisms.push_back(std::move(lens));
            }
        }
        return part;
    }

    // When an asset stands in for the fixtures and carries a light, each spot light of the set moves to the asset's bulb
    // (the asset's light offset, scaled and turned as the asset is placed). The set keeps its power, angle and colour: only the
    // mesh changes. An asset with no light leaves the spots where they were.
    static void moveToBulbs(const PartInput& input, const FixtureSet& set, std::size_t firstAsset, std::size_t firstSpot,
                            PartOutput& out)
    {
        if (!set.asset || !input.asset) return;
        const std::optional<PartAssetState> state = input.asset(set.asset->id);
        if (!state || state->lights.empty()) return;
        const AssetLight& light = state->lights.front();
        const std::size_t count = std::min(out.assets.size() - firstAsset, out.spots.size() - firstSpot);
        for (std::size_t i = 0; i < count; ++i) {
            const PartAssetPlacement& placed = out.assets[firstAsset + i];
            const Vec3 scale = placed.build.scale;
            const double ox = light.offset[0] * scale.x;
            const double oy = light.offset[1] * scale.y;
            const double oz = light.offset[2] * scale.z;
            const double c = std::cos(placed.build.rotationZ);
            const double s = std::sin(placed.build.rotationZ);
            SpotLight& spot = out.spots[firstSpot + i];
            spot.position = {placed.build.location.x + ox * c - oy * s, placed.build.location.y + ox * s + oy * c,
                             placed.build.location.z + oz};
        }
    }

    // A spot light just under each fixture, shining straight down as wide as its kind spreads light, as bright as its
    // watts give within its share of the room's area.
    static void addSpots(const FixtureSet& set, const FixtureKind& kind, const std::vector<Placed>& places, double roomArea,
                         PartOutput& out)
    {
        const double power = blenderWatts(fixtureLumens(set.power.value_or(kind.defaultPower()), roomArea, places.size()));
        const double drop = kind.size().height + ceilings::kLightBelow;
        for (const Placed& place : places) {
            const Vec2 c = planToWorld({place.at.x, place.at.y});
            SpotLight spot;
            spot.id = set.id;
            spot.position = {c.x, c.y, place.underside - drop};
            spot.facing = {0.0, 0.0, -1.0};
            spot.power = power;
            spot.angle = kind.lightAngle();
            out.spots.push_back(spot);
        }
    }
};

const PartMakerRegistrar registrar(std::make_unique<CeilingFixtureMaker>());

}

}
