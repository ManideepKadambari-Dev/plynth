#include "plynth/core/BuildParts.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/WallGeometry.h"

#include "parts/PartAssetBoxes.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <utility>
#include <string>

namespace plynth {

namespace {

// How far a decal stands off its surface, so it does not flicker against it.
constexpr double kDecalLift = 0.003;
// The thickness of the box a catalog asset of a decal is fitted into.
constexpr double kDecalAssetDepth = 0.02;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Where one decal lies: its centre, the way its face looks, and its two directions in the plane, all in world metres.
struct DecalPlace {
    Vec3 centre;
    Vec3 normal;
    Vec3 right;
    Vec3 up;
};

Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// A problem about one decal, as a warning.
BuildProblem decalProblem(const Floor& floor, const Decal& decal, std::string code, std::string message)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = decal.id;
    p.step = std::string(kCheckStep);
    return p;
}

// Works out where a decal lies. Empty with the code and message of the problem when its wall is gone.
bool placeOf(const Floor& floor, const Decal& decal, double elevation, DecalPlace& place, BuildProblem& problem)
{
    Vec3 up{0.0, 0.0, 1.0};
    if (decal.surface == DecalSurface::Wall) {
        const Wall* wall = decal.wall ? findWall(floor, *decal.wall) : nullptr;
        const WallCurve curve = wall ? wallCurve(floor, *wall) : WallCurve{};
        if (!wall || !curve.valid) {
            problem = decalProblem(floor, decal, "decal_wall_missing",
                                   "The decal " + decal.id + " is on the wall " + decal.wall.value_or(Id()) +
                                       ", which is not on this floor, so it is left out.");
            return false;
        }
        const CurveProjection hit = projectOntoCurve({decal.x, decal.y}, curve);
        Vec2 normal = rightOf(tangentAlong(curve, hit.offset));
        if (decal.side == WallSide::Left) normal = {-normal.x, -normal.y};
        const double reach = wall->thickness / 2.0 + kDecalLift;
        const Vec2 at = planToWorld({hit.position.x + normal.x * reach, hit.position.y + normal.y * reach});
        const Vec2 facing = planToWorld(normal);
        place.centre = {at.x, at.y, elevation + decal.z};
        place.normal = {facing.x, facing.y, 0.0};
        place.right = cross(up, place.normal);
        place.up = up;
        return true;
    }
    const Vec2 at = planToWorld({decal.x, decal.y});
    up = {0.0, 1.0, 0.0};
    if (decal.surface == DecalSurface::Floor) {
        place.centre = {at.x, at.y, elevation + kDecalLift};
        place.normal = {0.0, 0.0, 1.0};
    } else {
        const Id roomId = roomAt(floor, {decal.x, decal.y});
        const Room* room = roomId.empty() ? nullptr : findRoom(floor, roomId);
        const double ceiling = room && room->ceilingHeight ? *room->ceilingHeight : floor.ceilingHeight;
        place.centre = {at.x, at.y, elevation + ceiling - kDecalLift};
        place.normal = {0.0, 0.0, -1.0};
    }
    place.right = cross(up, place.normal);
    place.up = up;
    return true;
}

// Turns the plane's two directions about the normal by the decal's rotation, anticlockwise seen from the front.
void turn(DecalPlace& place, double degrees)
{
    const double a = degrees * std::numbers::pi / 180.0;
    const double c = std::cos(a);
    const double s = std::sin(a);
    const Vec3 r = place.right;
    const Vec3 u = place.up;
    place.right = {r.x * c + u.x * s, r.y * c + u.y * s, r.z * c + u.z * s};
    place.up = {-r.x * s + u.x * c, -r.y * s + u.y * c, -r.z * s + u.z * c};
}

// The four corners, bottom left first and anticlockwise seen from the front.
std::vector<Vec3> corners(const DecalPlace& place, double width, double height)
{
    const double hw = width / 2.0;
    const double hh = height / 2.0;
    std::vector<Vec3> out;
    for (const auto& [a, b] : {std::pair{-hw, -hh}, std::pair{hw, -hh}, std::pair{hw, hh}, std::pair{-hw, hh}}) {
        out.push_back({place.centre.x + place.right.x * a + place.up.x * b, place.centre.y + place.right.y * a + place.up.y * b,
                       place.centre.z + place.right.z * a + place.up.z * b});
    }
    return out;
}

// Lays every decal of the plan on its surface: one flat quad of four corners per decal, with the library material of the
// decal's id (a base colour and an opacity map). The Blender worker gives the quad its picture's UVs.
class DecalParts final : public PartMaker {
public:
    std::string_view id() const override { return "decals"; }
    int order() const override { return 18; }
    std::vector<std::string> kinds() const override { return {"decal"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed only for a plan that has decals, so other plans export as before.
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            if (!floor.decals.empty()) return true;
        }
        return false;
    }

    // One part for each decal of the floor, a catalog asset in its place when the decal has one that fits, and a warning for
    // each decal that cannot be laid.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Decal& decal : floor.decals) {
            DecalPlace place;
            BuildProblem problem;
            if (!placeOf(floor, decal, elevation, place, problem)) {
                out.problems.push_back(std::move(problem));
                continue;
            }
            turn(place, decal.rotation);
            std::vector<Vec3> quad = corners(place, decal.width, decal.height);
            if (decal.asset) {
                std::vector<Vec3> points = quad;
                for (const Vec3& p : quad) {
                    points.push_back({p.x + place.normal.x * kDecalAssetDepth, p.y + place.normal.y * kDecalAssetDepth,
                                      p.z + place.normal.z * kDecalAssetDepth});
                }
                const Vec2 outward = decal.surface == DecalSurface::Wall ? Vec2{place.normal.x, place.normal.y}
                                                                          : Vec2{place.up.x, place.up.y};
                const PartAssetTarget box = partassets::boxAround(points, outward);
                if (!partassets::takeFit(fitPartAsset(input, decal.id, "decal", "decal", decal.asset, PartAssetFit::Box, {box}), out)) {
                    continue;
                }
            }
            PartFace face;
            face.outline = std::move(quad);
            face.slot = partSlot("Decal", "Wall_Outside", decal.decal).slot;
            BuildPart part;
            part.object = plain(floor.id) + "_" + plain(decal.id) + "_Decal";
            part.kind = "decal";
            part.id = decal.id;
            part.bevel = false;
            part.uv = PartUv::World;
            part.faces.push_back(std::move(face));
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<DecalParts>());

}

}
