#include "BuildingGlass.h"

#include "ExportState.h"
#include "StepKit.h"

#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace plynth {

namespace nativeglass {

namespace {

// The material a slot of a placed mesh shows: the placement's own pick, else the building's material of that slot.
const NativeMaterial* materialOf(const NativeScene& scene, const NativeInstance& inst, std::size_t submesh, const std::string& slot)
{
    const auto byKey = [&](const std::string& key) -> const NativeMaterial* {
        for (const NativeMaterial& m : scene.materials) {
            if (m.key == key) return &m;
        }
        return nullptr;
    };
    if (submesh < inst.materials.size() && !inst.materials[submesh].empty()) {
        if (const NativeMaterial* own = byKey(inst.materials[submesh])) return own;
    }
    // The building's own materials have the slot's name as their key; a library asset's may only share the slot name.
    if (const NativeMaterial* own = byKey(slot)) return own;
    for (const NativeMaterial& m : scene.materials) {
        if (m.slot == slot) return &m;
    }
    return nullptr;
}

bool seesThrough(const NativeMaterial* material) { return material != nullptr && material->alpha == NativeAlpha::Blend; }

bool hasTag(const NativeInstance& inst, std::string_view tag)
{
    return std::find(inst.tags.begin(), inst.tags.end(), tag) != inst.tags.end();
}

// True for what the engine puts in the inside half of a building sent in two halves.
bool isInside(const NativeInstance& inst)
{
    if (inst.group == "shell_inside" || hasTag(inst, "Plynth.Inside")) return true;
    return inst.group == "props" && hasTag(inst, "Plynth.Part") && !hasTag(inst, "Plynth.Outside");
}

Vec3 placed(const NativeMatrix& m, Vec3 p)
{
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}

Vec3 turned(const NativeMatrix& m, Vec3 p)
{
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z};
}

bool mirrors(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]) < 0.0;
}

// The glass of one half of the building while it is gathered.
struct Glass {
    NativeMesh mesh;
    std::vector<char> leaf;                                         // one for each point: 1 on a pane of a leaf that swings
    std::vector<std::pair<std::string, std::vector<std::uint32_t>>> runs; // the triangles by slot
    std::vector<std::string> keys;                                  // the material of each run
    bool tangents = true;
    bool colours = false;
    bool named = false;                                             // a source named its materials

    std::size_t runOf(const std::string& slot, const std::string& key)
    {
        for (std::size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].first == slot) return i;
        }
        runs.emplace_back(slot, std::vector<std::uint32_t>{});
        keys.push_back(key);
        return runs.size() - 1;
    }
};

// Adds the chosen slots of a placed mesh, moved to where it stands.
void addGlass(Glass& out, const NativeScene& scene, const NativeInstance& inst, const std::vector<std::size_t>& submeshes, bool leaf)
{
    const NativeMesh& mesh = scene.meshes[inst.mesh];
    const std::size_t count = mesh.positions.size();
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == count;
    const bool hasNormals = mesh.normals.size() == count;
    const bool hasTangents = mesh.tangents.size() == count;
    const bool hasColours = mesh.colours.size() == count;
    const bool flip = mirrors(inst.transform);
    out.tangents = out.tangents && hasTangents;
    out.colours = out.colours || hasColours;
    out.named = out.named || !inst.materials.empty();
    std::vector<std::int64_t> moved(count, -1);
    for (const std::size_t s : submeshes) {
        const NativeSubmesh& sub = mesh.submeshes[s];
        const NativeMaterial* material = materialOf(scene, inst, s, sub.slot);
        std::vector<std::uint32_t>& run =
            out.runs[out.runOf(material ? material->slot : sub.slot, material ? material->key : std::string())].second;
        for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
            std::array<std::uint32_t, 3> corner{mesh.indices[at], mesh.indices[at + 1], mesh.indices[at + 2]};
            if (flip) std::swap(corner[1], corner[2]);
            for (const std::uint32_t old : corner) {
                if (moved[old] < 0) {
                    moved[old] = static_cast<std::int64_t>(out.mesh.positions.size());
                    out.mesh.positions.push_back(nativekit::toFloat(placed(inst.transform, nativekit::toVec(mesh.positions[old]))));
                    const Vec3 normal = hasNormals ? turned(inst.transform, nativekit::toVec(mesh.normals[old])) : Vec3{0.0, 0.0, 1.0};
                    out.mesh.normals.push_back(nativekit::toFloat(nativekit::normalized(normal)));
                    Float4 tangent{1.0f, 0.0f, 0.0f, 1.0f};
                    if (hasTangents) {
                        const Float4& t = mesh.tangents[old];
                        const Vec3 way = nativekit::normalized(turned(inst.transform, Vec3{t.x, t.y, t.z}));
                        tangent = {static_cast<float>(way.x), static_cast<float>(way.y), static_cast<float>(way.z), flip ? -t.w : t.w};
                    }
                    out.mesh.tangents.push_back(tangent);
                    out.mesh.uvs[0].push_back(hasUv ? mesh.uvs[0][old] : Float2{});
                    out.mesh.colours.push_back(hasColours ? mesh.colours[old] : Float4{1.0f, 0.5f, 1.0f, 1.0f});
                    out.leaf.push_back(leaf ? 1 : 0);
                }
                run.push_back(static_cast<std::uint32_t>(moved[old]));
            }
        }
    }
}

// Adds the collision of a pane that never moves, as the closed shapes it had, or its box.
void addCollision(Glass& out, const NativeMesh& mesh, const NativeMatrix& matrix)
{
    if (mesh.collision == AssemblyCollision::None) return;
    std::vector<std::vector<Float3>> hulls = mesh.hulls;
    if (hulls.empty()) {
        std::vector<Float3> box;
        for (const float z : {mesh.boundsMin.z, mesh.boundsMax.z}) {
            for (const float y : {mesh.boundsMin.y, mesh.boundsMax.y}) {
                for (const float x : {mesh.boundsMin.x, mesh.boundsMax.x}) box.push_back(Float3{x, y, z});
            }
        }
        hulls.push_back(std::move(box));
    }
    for (std::vector<Float3>& hull : hulls) {
        for (Float3& p : hull) p = nativekit::toFloat(placed(matrix, nativekit::toVec(p)));
        out.mesh.hulls.push_back(std::move(hull));
    }
}

// Fills the second and third UV sets: which panes swing, and the lit value and room of the window each pane belongs to.
void markWindows(Glass& glass, nativefar::P3 middle, const nativefar::RoomTable& rooms)
{
    NativeMesh& mesh = glass.mesh;
    std::map<std::tuple<float, float, float>, std::uint32_t> places;
    std::vector<std::array<std::uint32_t, 3>> corners;
    for (std::size_t at = 0; at + 2 < mesh.indices.size(); at += 3) {
        std::array<std::uint32_t, 3> face{};
        for (std::size_t c = 0; c < 3; ++c) {
            const Float3& p = mesh.positions[mesh.indices[at + c]];
            face[c] = places.emplace(std::make_tuple(p.x, p.y, p.z), static_cast<std::uint32_t>(places.size())).first->second;
        }
        corners.push_back(face);
    }
    const std::vector<std::vector<std::size_t>> groups = nativefar::faceGroups(corners);
    std::vector<nativefar::Pane> panes;
    for (const std::vector<std::size_t>& group : groups) {
        nativefar::Pane pane;
        double biggest = -1.0;
        for (const std::size_t face : group) {
            Vec3 p[3];
            for (std::size_t c = 0; c < 3; ++c) {
                p[c] = nativekit::toVec(mesh.positions[mesh.indices[face * 3 + c]]);
                pane.points.push_back({p[c].x, p[c].y, p[c].z});
            }
            const Vec3 n = nativekit::cross(p[1] - p[0], p[2] - p[0]);
            const double area = nativekit::length(n);
            if (area > biggest) {
                biggest = area;
                const Vec3 unit = nativekit::normalized(n);
                pane.normal = {unit.x, unit.y, unit.z};
            }
        }
        panes.push_back(std::move(pane));
    }
    const std::vector<nativefar::WindowMark> marks = nativefar::windowMarks(panes, middle, &rooms);
    std::vector<Float2> leafMarks(mesh.positions.size());
    std::vector<Float2> roomMarks(mesh.positions.size());
    for (std::size_t i = 0; i < leafMarks.size(); ++i) leafMarks[i].x = glass.leaf[i] ? 1.0f : 0.0f;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        if (!marks[g].window) continue;
        for (const std::size_t face : groups[g]) {
            for (std::size_t c = 0; c < 3; ++c) {
                const std::uint32_t point = mesh.indices[face * 3 + c];
                leafMarks[point].y = static_cast<float>(1.0 + marks[g].value);
                roomMarks[point].x = static_cast<float>(marks[g].room);
            }
        }
    }
    mesh.uvs.push_back(std::move(leafMarks));
    mesh.uvs.push_back(std::move(roomMarks));
}

// The middle of the building, which says which way out a window faces.
nativefar::P3 middleOf(const NativeScene& scene)
{
    Vec3 low{1e300, 1e300, 1e300};
    Vec3 high{-1e300, -1e300, -1e300};
    for (const NativeInstance& inst : scene.instances) {
        if (inst.kind == "item" || inst.kind == "site" || inst.group == "far" || inst.group == "exterior") continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 p = placed(inst.transform, Vec3{(corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x,
                                                       (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y,
                                                       (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z});
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
    }
    return {(low.x + high.x) / 2.0, (low.y + high.y) / 2.0, (low.z + high.z) / 2.0};
}

// A leaf without its glass, in the leaf's own frame, with the leaf's collision.
NativeMesh stillCopy(const NativeMesh& leaf, const std::vector<std::size_t>& solid)
{
    NativeMesh out;
    out.collision = leaf.collision;
    out.hulls = leaf.hulls;
    const std::size_t count = leaf.positions.size();
    std::vector<std::int64_t> moved(count, -1);
    out.uvs.resize(leaf.uvs.size());
    for (const std::size_t s : solid) {
        const NativeSubmesh& sub = leaf.submeshes[s];
        NativeSubmesh next;
        next.slot = sub.slot;
        next.firstIndex = static_cast<std::uint32_t>(out.indices.size());
        next.indexCount = sub.indexCount;
        for (std::uint32_t at = sub.firstIndex; at < sub.firstIndex + sub.indexCount; ++at) {
            const std::uint32_t old = leaf.indices[at];
            if (moved[old] < 0) {
                moved[old] = static_cast<std::int64_t>(out.positions.size());
                out.positions.push_back(leaf.positions[old]);
                if (leaf.normals.size() == count) out.normals.push_back(leaf.normals[old]);
                if (leaf.tangents.size() == count) out.tangents.push_back(leaf.tangents[old]);
                if (leaf.colours.size() == count) out.colours.push_back(leaf.colours[old]);
                for (std::size_t set = 0; set < leaf.uvs.size(); ++set) {
                    out.uvs[set].push_back(old < leaf.uvs[set].size() ? leaf.uvs[set][old] : Float2{});
                }
            }
            out.indices.push_back(static_cast<std::uint32_t>(moved[old]));
        }
        out.submeshes.push_back(std::move(next));
    }
    return out;
}

// A mesh name no mesh of the scene has yet.
std::string freeName(const NativeScene& scene, const std::string& wanted)
{
    const auto taken = [&](const std::string& name) {
        return std::any_of(scene.meshes.begin(), scene.meshes.end(), [&](const NativeMesh& m) { return m.name == name; });
    };
    std::string name = wanted;
    for (int n = 2; taken(name); ++n) name = wanted + "_" + std::to_string(n);
    return name;
}

// Takes meshes out of the scene that no placement uses any more and renumbers the placements and the leaves.
void dropMeshes(NativeScene& scene, const std::set<std::size_t>& gone, NativeOpeningsGlass& leaves)
{
    std::set<std::size_t> used;
    for (const NativeInstance& inst : scene.instances) used.insert(inst.mesh);
    std::vector<std::size_t> moved(scene.meshes.size(), 0);
    std::vector<NativeMesh> kept;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        if (gone.count(i) != 0 && used.count(i) == 0) continue;
        moved[i] = kept.size();
        kept.push_back(std::move(scene.meshes[i]));
    }
    scene.meshes = std::move(kept);
    for (NativeInstance& inst : scene.instances) inst.mesh = moved[inst.mesh];
    std::map<std::size_t, std::size_t> stillOf;
    for (const auto& [leaf, still] : leaves.stillOf) stillOf[moved[leaf]] = moved[still];
    leaves.stillOf = std::move(stillOf);
    std::set<std::size_t> glassOnly;
    for (const std::size_t leaf : leaves.glassOnly) glassOnly.insert(moved[leaf]);
    leaves.glassOnly = std::move(glassOnly);
}

}

NativeOpeningsGlass joinBuildingGlass(NativeScene& scene, const nativefar::RoomTable& rooms)
{
    NativeOpeningsGlass out;
    out.rooms = rooms.order;
    if (std::any_of(scene.instances.begin(), scene.instances.end(), [&](const NativeInstance& i) { return i.mesh >= scene.meshes.size(); })) return out;
    const bool halves = std::any_of(scene.instances.begin(), scene.instances.end(),
                                    [](const NativeInstance& i) { return i.group == "shell_inside"; });
    const nativefar::P3 middle = middleOf(scene);
    std::array<Glass, 2> glass; // the outside or the whole building, then the inside
    for (Glass& g : glass) g.mesh.uvs.emplace_back();

    std::set<std::size_t> gone;
    std::vector<NativeInstance> kept;
    const std::size_t count = scene.instances.size();
    for (std::size_t i = 0; i < count; ++i) {
        const NativeInstance inst = scene.instances[i];
        const bool apart = inst.library || inst.kind == "decal" || inst.kind == "kit" || inst.group == "far" || inst.group == "exterior";
        std::vector<std::size_t> clear;
        std::vector<std::size_t> solid;
        if (!apart) {
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                (seesThrough(materialOf(scene, inst, s, mesh.submeshes[s].slot)) ? clear : solid).push_back(s);
            }
        }
        Glass& into = glass[halves && isInside(inst) ? 1 : 0];
        if (clear.empty() || (!inst.opening && !solid.empty())) {
            kept.push_back(inst);
            continue;
        }
        addGlass(into, scene, inst, clear, inst.opening.has_value());
        if (!inst.opening) {
            addCollision(into, scene.meshes[inst.mesh], inst.transform);
            gone.insert(inst.mesh);
            continue;
        }
        kept.push_back(inst);
        if (solid.empty()) {
            out.glassOnly.insert(inst.mesh);
        } else if (out.stillOf.count(inst.mesh) == 0) {
            NativeMesh still = stillCopy(scene.meshes[inst.mesh], solid);
            still.name = freeName(scene, scene.meshes[inst.mesh].name + std::string(kStillWord));
            setMeshHash(still);
            out.stillOf[inst.mesh] = addSceneMesh(scene, std::move(still));
        }
    }
    scene.instances = std::move(kept);

    for (std::size_t half = 0; half < glass.size(); ++half) {
        Glass& g = glass[half];
        if (g.runs.empty()) continue;
        NativeMesh& mesh = g.mesh;
        NativeInstance inst;
        for (std::size_t r = 0; r < g.runs.size(); ++r) {
            const auto& [slot, indices] = g.runs[r];
            mesh.submeshes.push_back(NativeSubmesh{static_cast<std::uint32_t>(mesh.indices.size()), static_cast<std::uint32_t>(indices.size()), slot});
            mesh.indices.insert(mesh.indices.end(), indices.begin(), indices.end());
            if (g.named) inst.materials.push_back(g.keys[r]);
        }
        if (!g.tangents) mesh.tangents.clear();
        if (!g.colours) mesh.colours.clear();
        mesh.translucent = true;
        mesh.collision = mesh.hulls.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx;
        markWindows(g, middle, rooms);
        const std::string object = scene.building + std::string(kGlassWord) + (half == 1 ? std::string(kInsideWord) : std::string());
        mesh.name = freeName(scene, "SM_" + object);
        setMeshHash(mesh);
        inst.mesh = addSceneMesh(scene, std::move(mesh));
        inst.object = object;
        inst.kind = "glass";
        inst.group = !halves ? "shell" : (half == 1 ? "shell_inside" : "shell_outside");
        inst.interior = half == 1;
        scene.instances.push_back(std::move(inst));
    }
    dropMeshes(scene, gone, out);
    return out;
}

}

namespace {

// Notes the rooms the windows light while every room still has its own floor, before the kit takes the floors' place.
class WindowRoomsStep final : public NativeStep {
public:
    std::string_view id() const override { return "window_rooms"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 240; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (state && state->link) state->windowRooms = nativefar::roomTableOf(context.scene);
        return {};
    }
};

// Joins the building's glass for an engine link, after the far version was made from the doors and windows as they are.
class BuildingGlassStep final : public NativeStep {
public:
    std::string_view id() const override { return "building_glass"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 260; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        state->openingsGlass = nativeglass::joinBuildingGlass(
            context.scene, state->windowRooms ? *state->windowRooms : nativefar::roomTableOf(context.scene));
        return {};
    }
};

const NativeStepRegistrar kRoomsRegistrar(std::make_unique<WindowRoomsStep>());
const NativeStepRegistrar kGlassRegistrar(std::make_unique<BuildingGlassStep>());

}

}
