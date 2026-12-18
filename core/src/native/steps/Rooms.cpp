#include "StepSupport.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

// Adds the polygons of a room's floor (facing up) or ceiling (facing down) at height z, with UVs on the world plane, y turned
// for ceilings.
NativeMesh surface(const std::vector<WorldPolygon>& polygons, double z, bool up, const std::string& slot, const std::string& name)
{
    MeshBuilder builder;
    for (const WorldPolygon& polygon : polygons) {
        std::vector<Vec2> outline = cleanRing(polygon.outline);
        std::vector<std::vector<Vec2>> holes;
        for (const auto& hole : polygon.holes) {
            std::vector<Vec2> clean = cleanRing(hole);
            if (clean.size() >= 3) holes.push_back(std::move(clean));
        }
        if (outline.size() < 3) continue;
        std::vector<Vec2> flat = outline;
        for (const auto& hole : holes) flat.insert(flat.end(), hole.begin(), hole.end());
        std::vector<Vec3> points;
        std::vector<Vec2> uvs;
        for (const auto& t : triangulate(outline, holes)) {
            const std::array<int, 3> order = up ? t : std::array<int, 3>{t[0], t[2], t[1]};
            for (const int k : order) {
                const Vec2 p = flat[static_cast<std::size_t>(k)];
                points.push_back({p.x, p.y, z});
                uvs.push_back({p.x, up ? p.y : -p.y});
            }
        }
        builder.addTrianglesUv(points, uvs, slot);
    }
    return builder.take(name);
}

class RoomsStep final : public NativeStep {
public:
    std::string_view id() const override { return "rooms"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 120; }

    // Lays a floor and a ceiling in every room that closes.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        for (const FloorBuild& floor : plan.floors) {
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            const FloorMaterials* materials = materialsOf(plan, floor.id);
            for (std::size_t r = 0; r < floor.rooms.size(); ++r) {
                const RoomBuild& room = floor.rooms[r];
                const RoomMaterialIds* ids = materials && r < materials->rooms.size() ? &materials->rooms[r] : nullptr;
                const std::string floorSlot = ids && !ids->floorSlot.empty() ? ids->floorSlot : std::string(kNoRoomTypeLabel) + "_Floor";
                const std::string ceilingSlot =
                    ids && !ids->ceilingSlot.empty() ? ids->ceilingSlot : std::string(kNoRoomTypeLabel) + "_Ceiling";
                const std::string base = floor.id + "_" + room.id;
                if (!room.polygons.empty()) {
                    NativeMesh mesh = surface(room.polygons, room.floorZ, true, floorSlot, base + "_Floor");
                    if (!mesh.indices.empty()) {
                        context.objects.push_back(workObject(base + "_Floor", "floor", room.id, floor.id, "shell", true, std::move(mesh)));
                        context.objects.back().bevel = false;
                    }
                }
                if (!room.ceilingPolygons.empty()) {
                    NativeMesh mesh = surface(room.ceilingPolygons, room.ceilingZ, false, ceilingSlot, base + "_Ceiling");
                    if (!mesh.indices.empty()) {
                        context.objects.push_back(workObject(base + "_Ceiling", "ceiling", room.id, floor.id, "shell", true, std::move(mesh)));
                        context.objects.back().bevel = false;
                    }
                }
                ++context.counts.rooms;
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<RoomsStep>());

}

}
