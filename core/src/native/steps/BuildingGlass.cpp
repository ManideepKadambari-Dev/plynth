#include "BuildingGlass.h"

#include "ExportState.h"
#include "InteriorFloors.h"
#include "StepKit.h"

#include "../KeptWork.h"

#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/SceneMaterials.h"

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

// The material a slot of a placed mesh shows, or null.
const NativeMaterial* materialOf(const NativeScene& scene, const SceneMaterials& shown, const NativeInstance& inst, std::size_t submesh, const std::string& slot)
{
    const std::size_t found = shown.of(inst, submesh, slot);
    return found == SceneMaterials::kNone ? nullptr : &scene.materials[found];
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
void addGlass(Glass& out, const NativeScene& scene, const SceneMaterials& shown, const NativeInstance& inst, const std::vector<std::size_t>& submeshes, bool leaf)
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
        const NativeMaterial* material = materialOf(scene, shown, inst, s, sub.slot);
        // The panes of one window keep the slot of their own the export gave them.
        const bool own = !material || scene.partSlots.count(sub.slot) != 0;
        std::vector<std::uint32_t>& run = out.runs[out.runOf(own ? sub.slot : material->slot, material ? material->key : std::string())].second;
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

// The least depth of a pane's box, in metres: a pane left with its front alone still stops a player.
constexpr float kLeastPaneDepth = 0.01f;

// Adds the collision of a pane that never moves, as the closed shapes it had, or its box.
void addCollision(Glass& out, const NativeMesh& mesh, const NativeMatrix& matrix)
{
    if (mesh.collision == AssemblyCollision::None) return;
    std::vector<std::vector<Float3>> hulls = mesh.hulls;
    if (hulls.empty()) {
        Float3 low = mesh.boundsMin;
        Float3 high = mesh.boundsMax;
        for (float Float3::*axis : {&Float3::x, &Float3::y, &Float3::z}) {
            if (high.*axis - low.*axis >= 1e-4f) continue;
            low.*axis -= kLeastPaneDepth / 2.0f;
            high.*axis += kLeastPaneDepth / 2.0f;
        }
        std::vector<Float3> box;
        for (const float z : {low.z, high.z}) {
            for (const float y : {low.y, high.y}) {
                for (const float x : {low.x, high.x}) box.push_back(Float3{x, y, z});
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
                if (leaf.weathering.size() == count) out.weathering.push_back(leaf.weathering[old]);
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

// The form of the kept frame. Counted up when it changes.
constexpr std::string_view kFrameKey = "glass-frame-1";

// A glass triangle by its slot and its three corners, each with its place and first texture coordinates.
using PaneKey = std::pair<std::string, std::array<std::array<float, 5>, 3>>;
using PaneCount = std::map<PaneKey, int>;

// The key of the triangle that starts at an index. It starts with its smallest corner, so the same triangle has one key.
PaneKey paneKey(const NativeMesh& mesh, const std::string& slot, std::uint32_t at)
{
    PaneKey key{slot, {}};
    for (std::uint32_t c = 0; c < 3; ++c) {
        const std::uint32_t point = mesh.indices[at + c];
        const Float3& p = mesh.positions[point];
        const Float2 uv = !mesh.uvs.empty() && point < mesh.uvs[0].size() ? mesh.uvs[0][point] : Float2{};
        key.second[c] = {p.x, p.y, p.z, uv.x, uv.y};
    }
    std::rotate(key.second.begin(), std::min_element(key.second.begin(), key.second.end()), key.second.end());
    return key;
}

// Adds a number to the count of every triangle of a mesh.
void countPanes(const NativeMesh& mesh, int by, PaneCount& out)
{
    for (const NativeSubmesh& sub : mesh.submeshes) {
        for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) out[paneKey(mesh, sub.slot, at)] += by;
    }
}

// The points of a closed shape in order, so the same shape has one key.
using HullKey = std::vector<std::array<float, 3>>;
HullKey hullKey(const std::vector<Float3>& hull)
{
    HullKey key;
    for (const Float3& p : hull) key.push_back({p.x, p.y, p.z});
    std::sort(key.begin(), key.end());
    return key;
}

// Says whether two glass meshes hold the same kinds of values for each point.
bool sameStreams(const NativeMesh& sent, const NativeMesh* other)
{
    if (!other) return true;
    return sent.uvs.size() == other->uvs.size() && sent.normals.empty() == other->normals.empty() &&
           sent.tangents.empty() == other->tangents.empty() && sent.colours.empty() == other->colours.empty() &&
           sent.weathering.empty() == other->weathering.empty();
}

// Copies a point of one mesh to the end of another with the same kinds of values. Returns its new number.
std::int64_t addPoint(NativeMesh& to, const NativeMesh& from, std::uint32_t point)
{
    to.positions.push_back(from.positions[point]);
    if (!to.normals.empty()) to.normals.push_back(from.normals[point]);
    if (!to.tangents.empty()) to.tangents.push_back(from.tangents[point]);
    if (!to.colours.empty()) to.colours.push_back(from.colours[point]);
    if (!to.weathering.empty()) to.weathering.push_back(from.weathering[point]);
    for (std::size_t set = 0; set < to.uvs.size(); ++set) to.uvs[set].push_back(from.uvs[set][point]);
    return static_cast<std::int64_t>(to.positions.size()) - 1;
}

// Takes the points out that no triangle uses.
void dropLoosePoints(NativeMesh& mesh)
{
    std::vector<std::int64_t> moved(mesh.positions.size(), -1);
    std::vector<std::uint32_t> kept;
    for (std::uint32_t& index : mesh.indices) {
        if (moved[index] < 0) {
            moved[index] = static_cast<std::int64_t>(kept.size());
            kept.push_back(index);
        }
        index = static_cast<std::uint32_t>(moved[index]);
    }
    const auto pick = [&](auto& values) {
        if (values.empty()) return;
        auto out = values;
        out.resize(kept.size());
        for (std::size_t i = 0; i < kept.size(); ++i) out[i] = values[kept[i]];
        values = std::move(out);
    };
    pick(mesh.positions);
    pick(mesh.normals);
    pick(mesh.tangents);
    pick(mesh.colours);
    pick(mesh.weathering);
    for (auto& set : mesh.uvs) pick(set);
}

// A mesh with the given slots of another one only, or nothing when it has none of them.
std::optional<NativeMesh> onlySlots(const NativeMesh& mesh, const std::set<std::string>& slots)
{
    NativeMesh out = mesh;
    out.submeshes.clear();
    out.indices.clear();
    for (const NativeSubmesh& sub : mesh.submeshes) {
        if (!slots.count(sub.slot)) continue;
        out.submeshes.push_back(NativeSubmesh{static_cast<std::uint32_t>(out.indices.size()), sub.indexCount, sub.slot});
        out.indices.insert(out.indices.end(), mesh.indices.begin() + sub.firstIndex, mesh.indices.begin() + sub.firstIndex + sub.indexCount);
    }
    if (out.indices.empty()) return std::nullopt;
    dropLoosePoints(out);
    setMeshHash(out);
    return out;
}

}

NativeOpeningsGlass joinBuildingGlass(NativeScene& scene, const nativefar::RoomTable& given, const nativeexport::GlassFrame* whole,
                                      nativeexport::GlassFrame* used)
{
    nativefar::RoomTable rooms = given;
    if (whole) rooms.order = whole->rooms;
    NativeOpeningsGlass out;
    out.rooms = rooms.order;
    if (std::any_of(scene.instances.begin(), scene.instances.end(), [&](const NativeInstance& i) { return i.mesh >= scene.meshes.size(); })) return out;
    const bool halves = std::any_of(scene.instances.begin(), scene.instances.end(),
                                    [](const NativeInstance& i) { return i.group == "shell_inside"; });
    const nativefar::P3 middle = whole ? nativefar::P3{whole->middle[0], whole->middle[1], whole->middle[2]} : middleOf(scene);
    if (used) *used = nativeexport::GlassFrame{{middle.x, middle.y, middle.z}, rooms.order};
    const SceneMaterials shown(scene);
    // With the inside told apart by floor the panes of each floor are a mesh of their own, on both sides of the building, so
    // far glass can close a floor's windows before its rooms stop drawing. What spans several floors comes first.
    const bool byFloor = nativefloors::floorsApart(scene);
    const nativefloors::FloorParts parts(scene.floors);
    struct Side {
        Glass glass;
        std::string tag;
    };
    std::map<std::pair<std::size_t, std::size_t>, Side> sides; // by 0 for the outside or the whole building, 1 for the inside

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
                (seesThrough(materialOf(scene, shown, inst, s, mesh.submeshes[s].slot)) ? clear : solid).push_back(s);
            }
        }
        if (clear.empty() || (!inst.opening && !solid.empty())) {
            kept.push_back(inst);
            continue;
        }
        const bool inside = halves && isInside(inst);
        const std::string tag = !byFloor ? std::string() : (inside ? nativefloors::floorTagOf(inst) : parts.tagFor(scene, inst));
        const std::size_t half = inside ? 1 : 0;
        const std::size_t place = tag.empty() ? 0 : parts.placeOf(tag) + 1;
        Side& side = sides[{half, place}];
        side.tag = tag;
        Glass& into = side.glass;
        if (into.mesh.uvs.empty()) into.mesh.uvs.emplace_back();
        addGlass(into, scene, shown, inst, clear, inst.opening.has_value());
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

    std::array<std::size_t, 2> made{};
    for (auto& [place, side] : sides) {
        const std::size_t half = place.first;
        Glass& g = side.glass;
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
        ++made[half];
        const std::string object = scene.building + std::string(kGlassWord) + (half == 1 ? std::string(kInsideWord) : std::string()) +
                                   (made[half] > 1 ? "_" + std::to_string(made[half]) : std::string());
        mesh.name = freeName(scene, "SM_" + object);
        setMeshHash(mesh);
        inst.mesh = addSceneMesh(scene, std::move(mesh));
        inst.object = object;
        inst.kind = "glass";
        inst.group = !halves ? "shell" : (half == 1 ? "shell_inside" : "shell_outside");
        inst.interior = half == 1;
        if (!side.tag.empty()) inst.tags.push_back(side.tag);
        scene.instances.push_back(std::move(inst));
    }
    dropMeshes(scene, gone, out);
    return out;
}

void keepGlassFrame(const std::filesystem::path& file, const NativeScene& scene, const nativeexport::GlassFrame& frame)
{
    keptwork::Packer out;
    std::vector<std::string> hashes;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.kind == "glass" && inst.mesh < scene.meshes.size()) hashes.push_back(scene.meshes[inst.mesh].hash);
    }
    out.value(static_cast<std::uint64_t>(hashes.size()));
    for (const std::string& hash : hashes) out.text(hash);
    for (const double v : frame.middle) out.value(v);
    out.value(static_cast<std::uint64_t>(frame.rooms.size()));
    for (const std::string& room : frame.rooms) out.text(room);
    keptwork::writeKept(file, kFrameKey, out.bytes);
}

std::optional<nativeexport::GlassFrame> keptGlassFrame(const std::filesystem::path& file, const std::string& meshHash)
{
    const std::optional<std::string> bytes = keptwork::readKept(file, kFrameKey);
    if (!bytes) return std::nullopt;
    keptwork::Unpacker in(*bytes);
    bool found = false;
    for (std::uint64_t n = in.value<std::uint64_t>(); in.good && n > 0; --n) found = in.text() == meshHash || found;
    nativeexport::GlassFrame frame;
    for (double& v : frame.middle) v = in.value<double>();
    for (std::uint64_t n = in.value<std::uint64_t>(); in.good && n > 0; --n) frame.rooms.push_back(in.text());
    if (!in.finished() || !found) return std::nullopt;
    return frame;
}

GlassSwap swapGlass(const NativeMesh& sent, const NativeMesh* before, const NativeMesh* after)
{
    GlassSwap out;
    PaneCount count;
    if (before) countPanes(*before, -1, count);
    if (after) countPanes(*after, 1, count);
    std::map<HullKey, int> hulls;
    if (before) {
        for (const std::vector<Float3>& hull : before->hulls) --hulls[hullKey(hull)];
    }
    if (after) {
        for (const std::vector<Float3>& hull : after->hulls) ++hulls[hullKey(hull)];
    }
    const auto differs = [](const auto& entry) { return entry.second != 0; };
    out.changed = std::any_of(count.begin(), count.end(), differs) || std::any_of(hulls.begin(), hulls.end(), differs);
    if (!out.changed) return out;
    if (!sameStreams(sent, before) || !sameStreams(sent, after)) return out;
    std::set<std::string> touched;
    for (const auto& [pane, by] : count) {
        if (by != 0) touched.insert(pane.first);
    }

    // The sent triangles without the ones that go, slot by slot.
    std::vector<std::pair<std::string, std::vector<std::uint32_t>>> runs;
    NativeMesh mesh = sent;
    mesh.lods.clear();
    for (const NativeSubmesh& sub : sent.submeshes) {
        std::vector<std::uint32_t> kept;
        for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
            const auto found = count.find(paneKey(sent, sub.slot, at));
            if (found != count.end() && found->second < 0) {
                ++found->second;
                continue;
            }
            kept.insert(kept.end(), sent.indices.begin() + at, sent.indices.begin() + at + 3);
        }
        runs.emplace_back(sub.slot, std::move(kept));
    }
    if (std::any_of(count.begin(), count.end(), [](const auto& entry) { return entry.second < 0; })) return out;

    // The new ones at the end of their slot. A slot the glass did not have goes last.
    if (after) {
        std::vector<std::int64_t> moved(after->positions.size(), -1);
        for (const NativeSubmesh& sub : after->submeshes) {
            auto run = std::find_if(runs.begin(), runs.end(), [&](const auto& r) { return r.first == sub.slot; });
            for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
                const auto found = count.find(paneKey(*after, sub.slot, at));
                if (found == count.end() || found->second <= 0) continue;
                --found->second;
                if (run == runs.end()) run = runs.insert(runs.end(), {sub.slot, {}});
                for (std::uint32_t c = 0; c < 3; ++c) {
                    const std::uint32_t old = after->indices[at + c];
                    if (moved[old] < 0) moved[old] = addPoint(mesh, *after, old);
                    run->second.push_back(static_cast<std::uint32_t>(moved[old]));
                }
            }
        }
    }

    // Closed shapes of the panes that went and of the new ones.
    std::vector<std::vector<Float3>> shapes;
    for (const std::vector<Float3>& hull : sent.hulls) {
        const auto found = hulls.find(hullKey(hull));
        if (found != hulls.end() && found->second < 0) ++found->second;
        else shapes.push_back(hull);
    }
    if (std::any_of(hulls.begin(), hulls.end(), [](const auto& entry) { return entry.second < 0; })) return out;
    if (after) {
        for (const std::vector<Float3>& hull : after->hulls) {
            const auto found = hulls.find(hullKey(hull));
            if (found == hulls.end() || found->second <= 0) continue;
            --found->second;
            shapes.push_back(hull);
        }
    }
    mesh.hulls = std::move(shapes);
    mesh.collision = mesh.hulls.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx;

    mesh.submeshes.clear();
    mesh.indices.clear();
    for (const auto& [slot, indices] : runs) {
        if (indices.empty()) continue;
        mesh.submeshes.push_back(NativeSubmesh{static_cast<std::uint32_t>(mesh.indices.size()), static_cast<std::uint32_t>(indices.size()), slot});
        mesh.indices.insert(mesh.indices.end(), indices.begin(), indices.end());
    }
    if (mesh.hulls.empty() && sent.hulls.empty()) {
        out.slots.assign(touched.begin(), touched.end());
        out.part = onlySlots(mesh, touched);
    }
    dropLoosePoints(mesh);
    setMeshHash(mesh);
    out.mesh = std::move(mesh);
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
        nativeexport::GlassFrame used;
        state->openingsGlass = nativeglass::joinBuildingGlass(
            context.scene, state->windowRooms ? *state->windowRooms : nativefar::roomTableOf(context.scene),
            state->wholeGlass ? &*state->wholeGlass : nullptr, &used);
        state->glassFrame = std::move(used);
        return {};
    }
};

const NativeStepRegistrar kRoomsRegistrar(std::make_unique<WindowRoomsStep>());
const NativeStepRegistrar kGlassRegistrar(std::make_unique<BuildingGlassStep>());

}

}
