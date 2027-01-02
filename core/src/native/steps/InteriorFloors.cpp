#include "InteriorFloors.h"

#include "ExportState.h"
#include "MeshCut.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace plynth {

namespace nativefloors {

namespace {

// How far a placement may reach out of its floors, such as a slab edge or a skirting, and still belong to them.
constexpr double kReachOut = 0.5;
// How far from the edge of a hole the faces and parts of a shaft stand: a wall with its finish on both sides.
constexpr double kShaftSide = 0.35;
constexpr std::string_view kThroughWord = "_Through";

bool hasTag(const NativeInstance& inst, std::string_view tag)
{
    return std::find(inst.tags.begin(), inst.tags.end(), tag) != inst.tags.end();
}

// True for what the engine puts in the inside half of the building, by the rule the Unreal plugin follows
// (blueprint_plan.is_inside).
bool isInside(const NativeInstance& inst)
{
    if (inst.group == "exterior" || inst.group == "far") return false;
    if (inst.group == "shell_inside" || hasTag(inst, "Plynth.Inside")) return true;
    return inst.group == "props" && !hasTag(inst, "Plynth.Outside") && (hasTag(inst, "Plynth.Part") || hasTag(inst, "Plynth.Library"));
}

// A floor id as a word of an asset name.
std::string wordOf(const std::string& id)
{
    std::string out;
    for (const char c : id) out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '_');
    return out;
}

struct Box {
    Vec3 low;
    Vec3 high;
};

// The box a placed mesh fills in the world.
Box placedBox(const NativeMesh& mesh, const NativeMatrix& placement)
{
    Box out{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
    for (const float z : {mesh.boundsMin.z, mesh.boundsMax.z}) {
        for (const float y : {mesh.boundsMin.y, mesh.boundsMax.y}) {
            for (const float x : {mesh.boundsMin.x, mesh.boundsMax.x}) {
                const Float3 p = nativecut::moved(placement, Float3{x, y, z});
                out.low = {std::min<double>(out.low.x, p.x), std::min<double>(out.low.y, p.y), std::min<double>(out.low.z, p.z)};
                out.high = {std::max<double>(out.high.x, p.x), std::max<double>(out.high.y, p.y), std::max<double>(out.high.z, p.z)};
            }
        }
    }
    return out;
}

// Says whether a place on the plan is at the edge of a hole.
bool atEdge(Vec2 place, const std::vector<std::array<Vec2, 2>>& edges)
{
    return std::any_of(edges.begin(), edges.end(), [&](const std::array<Vec2, 2>& edge) {
        return projectOntoSegment(place, edge[0], edge[1]).distance <= kShaftSide;
    });
}

// Says whether an upright triangle stands along the edge of a hole. A long wall is two triangles, so the edge is looked for
// along the triangle and not at its middle.
bool standsAtEdge(const std::array<Float3, 3>& corner, const std::vector<std::array<Vec2, 2>>& edges)
{
    const Vec3 a{corner[1].x - corner[0].x, corner[1].y - corner[0].y, corner[1].z - corner[0].z};
    const Vec3 b{corner[2].x - corner[0].x, corner[2].y - corner[0].y, corner[2].z - corner[0].z};
    const Vec3 normal{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    const double size = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    if (size <= 0.0 || std::abs(normal.z) > 0.5 * size) return false;
    for (const std::array<Vec2, 2>& edge : edges) {
        for (const double t : {0.1, 0.3, 0.5, 0.7, 0.9}) {
            const Vec2 place{edge[0].x + (edge[1].x - edge[0].x) * t, edge[0].y + (edge[1].y - edge[0].y) * t};
            for (std::size_t c = 0; c < 3; ++c) {
                const Float3& p = corner[c];
                const Float3& q = corner[(c + 1) % 3];
                if (projectOntoSegment(place, Vec2{p.x, p.y}, Vec2{q.x, q.y}).distance <= kShaftSide) return true;
            }
        }
    }
    return false;
}

// Cuts the faces of a shaft out of a piece of the shell. They become a placement of their own at the end of the scene, or the
// whole piece is theirs. Returns true when the piece has other faces left.
bool cutShaft(NativeScene& scene, std::size_t at, const std::vector<std::array<Vec2, 2>>& edges)
{
    const NativeMesh whole = scene.meshes[scene.instances[at].mesh];
    std::vector<char> shaft(whole.indices.size() / 3, 0);
    std::vector<char> rest(shaft.size(), 1);
    for (std::size_t t = 0; t < shaft.size(); ++t) {
        std::array<Float3, 3> corner;
        for (std::size_t c = 0; c < 3; ++c) {
            corner[c] = nativecut::moved(scene.instances[at].transform, whole.positions[whole.indices[t * 3 + c]]);
        }
        if (!standsAtEdge(corner, edges)) continue;
        shaft[t] = 1;
        rest[t] = 0;
    }
    const auto found = std::count(shaft.begin(), shaft.end(), 1);
    if (found == 0) return true;
    if (static_cast<std::size_t>(found) == shaft.size()) return false;
    NativeMesh shaftPart = nativecut::pickTriangles(whole, shaft, false);
    shaftPart.name = whole.name + std::string(kThroughWord);
    // Collision shapes stay with the rest, which holds the same walls.
    if (!whole.hulls.empty()) {
        shaftPart.collision = AssemblyCollision::None;
        shaftPart.hulls.clear();
    }
    setMeshHash(shaftPart);
    NativeMesh restPart = nativecut::pickTriangles(whole, rest);
    NativeInstance twin = scene.instances[at];
    twin.materials = nativecut::materialsFor(whole, twin.materials, shaftPart);
    twin.object += std::string(kThroughWord);
    NativeInstance& inst = scene.instances[at];
    inst.materials = nativecut::materialsFor(whole, inst.materials, restPart);
    inst.mesh = addSceneMesh(scene, std::move(restPart));
    twin.mesh = addSceneMesh(scene, std::move(shaftPart));
    scene.instances.push_back(std::move(twin));
    return true;
}

}

std::string floorTagOf(const NativeInstance& instance)
{
    for (const std::string& tag : instance.tags) {
        if (tag.rfind(kFloorTag, 0) == 0) return tag;
    }
    return {};
}

bool floorsApart(const NativeScene& scene)
{
    return std::any_of(scene.instances.begin(), scene.instances.end(), [](const NativeInstance& i) { return !floorTagOf(i).empty(); });
}

FloorParts::FloorParts(const std::vector<NativeFloor>& floors)
{
    std::vector<NativeFloor> sorted = floors;
    std::stable_sort(sorted.begin(), sorted.end(), [](const NativeFloor& a, const NativeFloor& b) { return a.elevation < b.elevation; });
    const std::size_t each = std::max<std::size_t>(1, (sorted.size() + kMostFloorParts - 1) / kMostFloorParts);
    for (std::size_t first = 0; first < sorted.size(); first += each) {
        const std::size_t last = std::min(first + each, sorted.size()) - 1;
        Part part;
        part.tag = std::string(kFloorTag) + wordOf(sorted[first].id) + (last > first ? "_" + wordOf(sorted[last].id) : std::string());
        // The lowest part has no bottom and the highest no top, so a cellar floor and the inside of a roof stay with them.
        part.low = first == 0 ? -std::numeric_limits<double>::infinity() : sorted[first].elevation - kReachOut;
        part.high = last + 1 < sorted.size() ? std::max(sorted[last].top, sorted[last + 1].elevation) + kReachOut
                                             : std::numeric_limits<double>::infinity();
        for (std::size_t i = first; i <= last; ++i) partOf_[sorted[i].id] = parts_.size();
        parts_.push_back(std::move(part));
    }
}

std::string FloorParts::tagFor(const NativeScene& scene, const NativeInstance& instance) const
{
    const auto found = partOf_.find(instance.floor);
    if (found == partOf_.end() || instance.mesh >= scene.meshes.size()) return {};
    const Part& part = parts_[found->second];
    const Box box = placedBox(scene.meshes[instance.mesh], instance.transform);
    return box.low.z >= part.low && box.high.z <= part.high ? part.tag : std::string();
}

std::size_t FloorParts::placeOf(const std::string& tag) const
{
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        if (parts_[i].tag == tag) return i;
    }
    return parts_.size();
}

Shafts shaftsOf(const BuildPlan& plan)
{
    Shafts out;
    for (std::size_t f = 0; f < plan.floors.size(); ++f) {
        const SlabBuild& slab = plan.floors[f].slab;
        std::vector<std::array<Vec2, 2>> edges;
        const auto addRing = [&](const std::vector<Vec2>& ring, const std::vector<SlabSide>& sides) {
            for (std::size_t i = 0; i < ring.size() && i < sides.size(); ++i) {
                if (sides[i] == SlabSide::Well) edges.push_back({ring[i], ring[(i + 1) % ring.size()]});
            }
        };
        for (std::size_t p = 0; p < slab.polygons.size() && p < slab.sides.size(); ++p) {
            addRing(slab.polygons[p].outline, slab.sides[p].outline);
            for (std::size_t h = 0; h < slab.polygons[p].holes.size() && h < slab.sides[p].holes.size(); ++h) {
                addRing(slab.polygons[p].holes[h], slab.sides[p].holes[h]);
            }
        }
        // The hole is seen from the floor under the slab and from the one on it.
        for (const std::size_t floor : {f, f + 1}) {
            if (edges.empty() || floor >= plan.floors.size()) continue;
            std::vector<std::array<Vec2, 2>>& known = out[plan.floors[floor].id];
            known.insert(known.end(), edges.begin(), edges.end());
        }
    }
    return out;
}

void tagFloors(NativeScene& scene, const Shafts& shafts)
{
    if (std::none_of(scene.instances.begin(), scene.instances.end(), [](const NativeInstance& i) { return i.group == "shell_inside"; })) return;
    const FloorParts parts(scene.floors);
    const std::size_t count = scene.instances.size();
    for (std::size_t i = 0; i < count; ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (!isInside(inst) || inst.kind == "stair") continue;
        const std::string tag = parts.tagFor(scene, inst);
        if (tag.empty()) continue;
        const auto edges = shafts.find(inst.floor);
        if (edges != shafts.end()) {
            if (inst.group == "shell_inside") {
                if (!cutShaft(scene, i, edges->second)) continue;
            } else {
                const Box box = placedBox(scene.meshes[inst.mesh], inst.transform);
                if (atEdge({(box.low.x + box.high.x) / 2.0, (box.low.y + box.high.y) / 2.0}, edges->second)) continue;
            }
        }
        scene.instances[i].tags.push_back(tag);
    }
}

}

namespace {

// Tells the inside of a tall building apart by floor, after every mesh of the inside is there and before any are joined.
class InteriorFloorsStep final : public NativeStep {
public:
    std::string_view id() const override { return "interior_floors"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 253; }

    Status run(NativeBuildContext& context) const override
    {
        const nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link || !state->interiorFloors) return {};
        nativefloors::tagFloors(context.scene, state->builtPlan ? nativefloors::shaftsOf(*state->builtPlan) : nativefloors::Shafts{});
        return {};
    }
};

const NativeStepRegistrar kRegistrar(std::make_unique<InteriorFloorsStep>());

}

}
