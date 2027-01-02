#include "JoinMeshes.h"

#include "ExportState.h"
#include "InteriorFloors.h"
#include "MeshCut.h"
#include "SlotLook.h"

#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace plynth {

namespace nativejoin {

namespace {

using nativelook::kNoMaterial;
using nativelook::SlotLook;

constexpr double kMostSide = 4.0;
constexpr std::string_view kNoFloor = "Site";

bool isOneOf(const std::string& word, std::initializer_list<std::string_view> list)
{
    return std::find(list.begin(), list.end(), std::string_view(word)) != list.end();
}

bool hasTag(const NativeInstance& inst, std::string_view tag)
{
    return std::find(inst.tags.begin(), inst.tags.end(), tag) != inst.tags.end();
}

bool seesThrough(const NativeScene& scene, const SlotLook& look, const NativeInstance& inst, std::size_t submesh, const std::string& slot)
{
    const std::size_t m = look.of(inst, submesh, slot);
    return m != kNoMaterial && scene.materials[m].alpha == NativeAlpha::Blend;
}

// True for a placement a join may take: Plynth-made, never moving, solid all over and drawn at any distance.
bool isPlain(const NativeScene& scene, const SlotLook& look, const NativeInstance& inst)
{
    if (inst.library || inst.opening || inst.mesh >= scene.meshes.size() || !inst.customData.empty() || inst.minDistance != 0.0 ||
        inst.maxDistance != 0.0) {
        return false;
    }
    const std::vector<NativeSubmesh>& submeshes = scene.meshes[inst.mesh].submeshes;
    if (submeshes.empty()) return false;
    for (std::size_t s = 0; s < submeshes.size(); ++s) {
        if (seesThrough(scene, look, inst, s, submeshes[s].slot)) return false;
    }
    return true;
}

bool glows(const NativeScene& scene, const SlotLook& look, const NativeInstance& inst)
{
    const std::vector<NativeSubmesh>& submeshes = scene.meshes[inst.mesh].submeshes;
    for (std::size_t s = 0; s < submeshes.size(); ++s) {
        const std::size_t m = look.of(inst, s, submeshes[s].slot);
        if (m == kNoMaterial) continue;
        const NativeMaterial& material = scene.materials[m];
        if (material.emissionStrength > 0.0f && (material.emission[0] > 0.0f || material.emission[1] > 0.0f || material.emission[2] > 0.0f)) return true;
    }
    return false;
}

std::vector<Float3> boxCorners(const NativeMesh& mesh)
{
    std::vector<Float3> out;
    for (const float z : {mesh.boundsMin.z, mesh.boundsMax.z}) {
        for (const float y : {mesh.boundsMin.y, mesh.boundsMax.y}) {
            for (const float x : {mesh.boundsMin.x, mesh.boundsMax.x}) out.push_back(Float3{x, y, z});
        }
    }
    return out;
}

// The size of a placed mesh along the building's axes.
Vec3 placedSize(const NativeMesh& mesh, const NativeMatrix& placement)
{
    Vec3 low{1e300, 1e300, 1e300};
    Vec3 high{-1e300, -1e300, -1e300};
    for (const Float3& corner : boxCorners(mesh)) {
        const Float3 p = nativecut::moved(placement, corner);
        low = {std::min<double>(low.x, p.x), std::min<double>(low.y, p.y), std::min<double>(low.z, p.z)};
        high = {std::max<double>(high.x, p.x), std::max<double>(high.y, p.y), std::max<double>(high.z, p.z)};
    }
    return {high.x - low.x, high.y - low.y, high.z - low.z};
}

// The collision a mesh brings along, moved to where it stands.
std::vector<std::vector<Float3>> placedHulls(const NativeMesh& mesh, const NativeMatrix& placement)
{
    if (mesh.collision == AssemblyCollision::None) return {};
    std::vector<std::vector<Float3>> hulls = mesh.hulls;
    if (hulls.empty()) hulls.push_back(boxCorners(mesh));
    for (std::vector<Float3>& hull : hulls) {
        for (Float3& p : hull) p = nativecut::moved(placement, p);
    }
    return hulls;
}

std::string wordOf(const std::string& id)
{
    std::string out;
    for (const char c : id) out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '_');
    return out;
}

// Mesh names in use, without their case, as an engine tells names apart.
class Names {
public:
    explicit Names(const NativeScene& scene, const std::set<std::size_t>& leaving)
    {
        std::set<std::size_t> staying;
        for (std::size_t i = 0; i < scene.instances.size(); ++i) {
            if (leaving.count(i) == 0) staying.insert(scene.instances[i].mesh);
        }
        for (const std::size_t m : staying) {
            if (m < scene.meshes.size()) taken_.insert(lower(scene.meshes[m].name));
        }
    }

    std::string take(const std::string& wanted)
    {
        std::string name = wanted;
        for (int n = 2; !taken_.insert(lower(name)).second; ++n) name = wanted + "_" + std::to_string(n);
        return name;
    }

private:
    static std::string lower(std::string text)
    {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    std::set<std::string> taken_;
};

// What one joined mesh is made of and what its placement says.
struct Bucket {
    std::vector<std::size_t> instances;
    std::string object;      // the name without SM_
    NativeInstance placement;
};

struct Made {
    NativeMesh mesh;
    NativeInstance instance;
};

// Makes the meshes of a bucket, each with at most mostSlots materials in name order.
void makeJoined(const NativeScene& scene, const SlotLook& look, const Bucket& bucket, int mostSlots, Names& names, std::vector<Made>& made)
{
    struct Source {
        const NativeMesh* mesh = nullptr;
        const NativeInstance* inst = nullptr;
        NativeMesh renamed;                 // when the placement shows a material of another slot
        std::vector<std::string> slots;
    };
    std::vector<Source> sources(bucket.instances.size());
    std::map<std::string, std::string> keyOfSlot;
    bool named = false;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        Source& source = sources[i];
        source.inst = &scene.instances[bucket.instances[i]];
        source.mesh = &scene.meshes[source.inst->mesh];
        named = named || !source.inst->materials.empty();
        bool same = true;
        for (std::size_t s = 0; s < source.mesh->submeshes.size(); ++s) {
            const std::string& slot = source.mesh->submeshes[s].slot;
            const std::size_t m = look.of(*source.inst, s, slot);
            const bool own = m == kNoMaterial || scene.materials[m].slot.empty() || scene.partSlots.count(slot) != 0;
            const std::string shown = own ? slot : scene.materials[m].slot;
            // Only a placement with materials of its own is renamed. A slot keeps its name otherwise.
            source.slots.push_back(source.inst->materials.empty() ? slot : shown);
            same = same && source.slots.back() == slot;
            keyOfSlot.emplace(source.slots.back(), m == kNoMaterial ? std::string() : scene.materials[m].key);
        }
        if (!same) {
            source.renamed = *source.mesh;
            for (std::size_t s = 0; s < source.slots.size(); ++s) source.renamed.submeshes[s].slot = source.slots[s];
        }
    }
    std::vector<std::string> slots;
    for (const auto& [slot, key] : keyOfSlot) slots.push_back(slot);
    const std::size_t most = mostSlots > 0 ? static_cast<std::size_t>(mostSlots) : slots.size();
    std::vector<char> collided(sources.size(), 0);
    for (std::size_t first = 0; first < slots.size(); first += most) {
        const std::set<std::string> wanted(slots.begin() + static_cast<std::ptrdiff_t>(first),
                                           slots.begin() + static_cast<std::ptrdiff_t>(std::min(first + most, slots.size())));
        nativecut::MeshJoin join;
        std::vector<std::vector<Float3>> hulls;
        for (std::size_t i = 0; i < sources.size(); ++i) {
            const Source& source = sources[i];
            const NativeMesh& mesh = source.renamed.submeshes.empty() ? *source.mesh : source.renamed;
            std::vector<char> chosen(mesh.indices.size() / 3, 0);
            bool any = false;
            bool all = true;
            for (const NativeSubmesh& sub : mesh.submeshes) {
                if (wanted.count(sub.slot) == 0) {
                    all = false;
                    continue;
                }
                any = true;
                for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) chosen[at / 3] = 1;
            }
            if (!any) continue;
            join.add(mesh, source.inst->transform, all ? std::vector<char>{} : chosen);
            // A part's collision goes with the first mesh that holds faces of it.
            if (collided[i]) continue;
            collided[i] = 1;
            for (std::vector<Float3>& hull : placedHulls(*source.mesh, source.inst->transform)) hulls.push_back(std::move(hull));
        }
        if (join.empty()) continue;
        const std::string name = names.take("SM_" + bucket.object);
        NativeMesh mesh = join.finish(name);
        mesh.hulls = std::move(hulls);
        mesh.collision = mesh.hulls.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx;
        setMeshHash(mesh);
        NativeInstance inst = bucket.placement;
        inst.object = name.substr(3);
        for (const NativeSubmesh& sub : mesh.submeshes) {
            if (named) inst.materials.push_back(keyOfSlot[sub.slot]);
        }
        made.push_back({std::move(mesh), std::move(inst)});
    }
}

// Takes the meshes nothing places any more out of the scene.
void dropUnused(NativeScene& scene)
{
    std::vector<char> used(scene.meshes.size(), 0);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh < used.size()) used[inst.mesh] = 1;
    }
    std::vector<std::size_t> moved(scene.meshes.size(), 0);
    std::vector<NativeMesh> kept;
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        if (!used[m]) continue;
        moved[m] = kept.size();
        kept.push_back(std::move(scene.meshes[m]));
    }
    scene.meshes = std::move(kept);
    for (NativeInstance& inst : scene.instances) {
        if (inst.mesh < moved.size()) inst.mesh = moved[inst.mesh];
    }
}

// The floor's place, the floor, the surface, 1 for the rooms' side and the floor tag (InteriorFloors.h).
using BucketKey = std::tuple<std::size_t, std::string, std::string, int, std::string>;

// Puts the joined meshes of the buckets in place of what they are made of.
void joinBuckets(NativeScene& scene, std::map<BucketKey, Bucket>& buckets, int mostSlots)
{
    std::set<std::size_t> leaving;
    for (auto& [key, bucket] : buckets) {
        leaving.insert(bucket.instances.begin(), bucket.instances.end());
        // By name, so the same building always gives the same mesh.
        std::sort(bucket.instances.begin(), bucket.instances.end(), [&](std::size_t a, std::size_t b) {
            return std::tie(scene.instances[a].object, a) < std::tie(scene.instances[b].object, b);
        });
    }
    if (leaving.empty()) return;
    const SlotLook look(scene);
    Names names(scene, leaving);
    std::vector<Made> made;
    for (const auto& [key, bucket] : buckets) makeJoined(scene, look, bucket, mostSlots, names, made);
    std::vector<NativeInstance> kept;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (leaving.count(i) == 0) kept.push_back(std::move(scene.instances[i]));
    }
    for (Made& joined : made) {
        joined.instance.mesh = scene.meshes.size();
        scene.meshes.push_back(std::move(joined.mesh));
        kept.push_back(std::move(joined.instance));
    }
    scene.instances = std::move(kept);
    dropUnused(scene);
}

// The place of a floor in the plan, after the last one for anything that stands on none.
std::size_t floorPlace(const NativeScene& scene, const Id& floor)
{
    for (std::size_t i = 0; i < scene.floors.size(); ++i) {
        if (scene.floors[i].id == floor) return i;
    }
    return scene.floors.size();
}

// True when the building goes to the engine as an inside and an outside.
bool inHalves(const NativeScene& scene)
{
    return std::any_of(scene.instances.begin(), scene.instances.end(), [](const NativeInstance& i) { return i.group == "shell_inside"; });
}

// The name ending of a joined mesh of the rooms' side. When the inside is told apart by floor, what runs through several
// floors has a word of its own, so no mesh of a floor ever takes its name.
std::string insideWord(bool inside, bool apart, const std::string& tag)
{
    if (!inside) return {};
    return apart && tag.empty() ? "_Through_Inside" : "_Inside";
}

}

bool joinsParts(const std::string& kind, Vec3 size, bool glowing)
{
    if (kind.empty() || glowing || !surfaceOf(kind).empty()) return false;
    if (isOneOf(kind, {"item", "dressing", "stair", "gate", "decal", "light", "ceiling_fixture"})) return false;
    if (isOneOf(kind, {"kit", "glass", "far", "exterior", "merged"})) return false;
    if (isOneOf(kind, {"trim", "band", "frame", "surround", "railing", "guard", "void_railing", "rafter", "beam", "half_timber", "thresholds",
                       "corner_post", "column", "jali", "slat_screen", "door", "window"})) {
        return true;
    }
    return std::max({size.x, size.y, size.z}) <= kMostSide;
}

std::string surfaceOf(const std::string& kind)
{
    if (kind == "walls") return "Walls";
    if (kind == "floor" || kind == "slab") return "Floors";
    if (kind == "ceiling" || kind == "roof") return "Ceilings";
    return {};
}

void joinPartsByFloor(NativeScene& scene)
{
    const bool halves = inHalves(scene);
    const bool apart = nativefloors::floorsApart(scene);
    const SlotLook look(scene);
    std::map<BucketKey, Bucket> buckets;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (!isPlain(scene, look, inst) || !joinsParts(inst.kind, placedSize(scene.meshes[inst.mesh], inst.transform), glows(scene, look, inst))) continue;
        const bool inside = halves && !hasTag(inst, "Plynth.Outside") && (inst.interior || hasTag(inst, "Plynth.Inside"));
        const std::string tag = inside ? nativefloors::floorTagOf(inst) : std::string();
        Bucket& bucket = buckets[{floorPlace(scene, inst.floor), inst.floor, std::string(), inside ? 1 : 0, tag}];
        if (bucket.instances.empty()) {
            const std::string floor = wordOf(inst.floor);
            bucket.object = scene.building + "_Merged_" + (floor.empty() ? std::string(kNoFloor) : floor) + insideWord(inside, apart, tag);
            bucket.placement.kind = "merged";
            bucket.placement.id = inst.floor;
            bucket.placement.floor = inst.floor;
            bucket.placement.group = "props";
            bucket.placement.interior = inside;
            bucket.placement.tags = {"Plynth.Part", "Part.Kind:merged"};
            if (halves && !inside) bucket.placement.tags.push_back("Plynth.Outside");
            if (!tag.empty()) bucket.placement.tags.push_back(tag);
        }
        bucket.instances.push_back(i);
    }
    joinBuckets(scene, buckets, kMostPartSlots);
}

void joinShell(NativeScene& scene, bool byFloor, int mostSlots)
{
    const bool apart = nativefloors::floorsApart(scene);
    const SlotLook look(scene);
    std::map<BucketKey, Bucket> buckets;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        const std::string surface = surfaceOf(inst.kind);
        if (surface.empty() || (inst.group != "shell" && inst.group != "shell_inside" && inst.group != "shell_outside") || !isPlain(scene, look, inst)) continue;
        const bool inside = inst.group == "shell_inside";
        const Id floor = byFloor ? inst.floor : Id();
        const std::string tag = nativefloors::floorTagOf(inst);
        Bucket& bucket = buckets[{byFloor ? floorPlace(scene, floor) : 0, floor, surface, inside ? 1 : 0, tag}];
        if (bucket.instances.empty()) {
            bucket.object = scene.building + (floor.empty() ? std::string() : "_" + wordOf(floor)) + "_" + surface + insideWord(inside, apart, tag);
            // The kind the checks and the reports read: walls are measured against the plan.
            bucket.placement.kind = surface == "Walls" ? "walls" : (surface == "Floors" ? "floor" : "ceiling");
            bucket.placement.id = floor;
            bucket.placement.floor = floor;
            bucket.placement.group = inst.group;
            bucket.placement.interior = inside;
            if (!tag.empty()) bucket.placement.tags.push_back(tag);
        }
        bucket.instances.push_back(i);
    }
    joinBuckets(scene, buckets, mostSlots);
}

void cutLibraryGlass(NativeScene& scene)
{
    const SlotLook look(scene);
    std::map<std::size_t, std::vector<std::size_t>> placements;
    std::set<std::size_t> whole;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
        placements[inst.mesh].push_back(i);
        if (inst.opening) whole.insert(inst.mesh);
    }
    // Each mesh is cut on its own, so they are cut side by side and put into the scene after, in order.
    struct Cut {
        std::size_t mesh = 0;
        const std::vector<std::size_t>* placements = nullptr;
        bool made = false;
        std::vector<char> clear;
        std::vector<NativeSubmesh> submeshes;
        NativeMesh solid;
        NativeMesh glass;
    };
    std::vector<Cut> cuts;
    for (const auto& [m, list] : placements) {
        if (whole.count(m) != 0) continue;
        Cut cut;
        cut.mesh = m;
        cut.placements = &list;
        cuts.push_back(std::move(cut));
    }
    tbb::parallel_for(std::size_t(0), cuts.size(), [&](std::size_t at) {
        Cut& cut = cuts[at];
        const std::vector<std::size_t>& list = *cut.placements;
        const NativeMesh& mesh = scene.meshes[cut.mesh];
        const auto clearOf = [&](const NativeInstance& inst) {
            std::vector<char> clear;
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) clear.push_back(seesThrough(scene, look, inst, s, mesh.submeshes[s].slot) ? 1 : 0);
            return clear;
        };
        const std::vector<char> clear = clearOf(scene.instances[list.front()]);
        if (std::count(clear.begin(), clear.end(), 1) == 0 || std::count(clear.begin(), clear.end(), 0) == 0) return;
        // Copies that differ in what is glass keep the mesh as it is.
        if (std::any_of(list.begin(), list.end(), [&](std::size_t i) { return clearOf(scene.instances[i]) != clear; })) return;
        std::vector<char> solidFaces(mesh.indices.size() / 3, 1);
        std::vector<char> clearFaces(mesh.indices.size() / 3, 0);
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            if (!clear[s]) continue;
            const NativeSubmesh& sub = mesh.submeshes[s];
            for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
                solidFaces[k / 3] = 0;
                clearFaces[k / 3] = 1;
            }
        }
        cut.solid = nativecut::pickTriangles(mesh, solidFaces, false);
        cut.solid.translucent = false;
        setMeshHash(cut.solid);
        cut.glass = nativecut::pickTriangles(mesh, clearFaces, false);
        cut.glass.name = mesh.name + "_Glass";
        cut.glass.translucent = true;
        cut.glass.collision = AssemblyCollision::None;
        cut.glass.hulls.clear();
        setMeshHash(cut.glass);
        cut.clear = clear;
        cut.submeshes = mesh.submeshes;
        cut.made = true;
    });
    for (Cut& done : cuts) {
        if (!done.made) continue;
        const std::vector<char>& clear = done.clear;
        const std::vector<NativeSubmesh>& submeshes = done.submeshes;
        scene.meshes[done.mesh] = std::move(done.solid);
        const std::size_t glassMesh = addSceneMesh(scene, std::move(done.glass));
        for (const std::size_t i : *done.placements) {
            NativeInstance pane = scene.instances[i];
            std::vector<std::string> solidKeys;
            std::vector<std::string> clearKeys;
            for (std::size_t s = 0; s < submeshes.size(); ++s) {
                if (submeshes[s].indexCount == 0) continue; // the cut leaves it out
                const std::size_t shown = look.of(pane, s, submeshes[s].slot);
                (clear[s] ? clearKeys : solidKeys).push_back(shown == kNoMaterial ? std::string() : scene.materials[shown].key);
            }
            pane.mesh = glassMesh;
            pane.object += "_Glass";
            pane.kind = "glass";
            pane.library.reset();
            // Its slots name the materials already, unless another material has the same slot.
            pane.materials.clear();
            const NativeMesh& cut = scene.meshes[glassMesh];
            for (std::size_t s = 0; s < cut.submeshes.size() && s < clearKeys.size(); ++s) {
                const std::size_t bySlot = look.of(pane, s, cut.submeshes[s].slot);
                if (bySlot != kNoMaterial && scene.materials[bySlot].key == clearKeys[s]) continue;
                pane.materials = clearKeys;
                break;
            }
            // The glass of a placed asset is a part of the building now, on the side of it the asset is on.
            std::erase_if(pane.tags, [](const std::string& tag) { return tag != "Plynth.Inside" && tag != "Plynth.Outside"; });
            pane.tags.insert(pane.tags.begin(), "Plynth.Part");
            scene.instances[i].materials = std::move(solidKeys);
            scene.instances.push_back(std::move(pane));
        }
    }
}

}

namespace {

// The glass of the library assets a link places, before the building's glass is joined.
class LibraryGlassStep final : public NativeStep {
public:
    std::string_view id() const override { return "library_glass"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 252; }

    Status run(NativeBuildContext& context) const override
    {
        const nativeexport::State* state = nativeexport::g_state;
        if (state && state->link && state->shaping.glassTogether) nativejoin::cutLibraryGlass(context.scene);
        return {};
    }
};

// The small parts of each floor, after the far version was made from them as they are.
class JoinPartsStep final : public NativeStep {
public:
    std::string_view id() const override { return "join_parts"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 254; }

    Status run(NativeBuildContext& context) const override
    {
        const nativeexport::State* state = nativeexport::g_state;
        if (state && state->link && state->shaping.partsApart && state->shaping.mergeParts) nativejoin::joinPartsByFloor(context.scene);
        return {};
    }
};

// The shell of each floor, after the kit put its pieces in.
class JoinShellStep final : public NativeStep {
public:
    std::string_view id() const override { return "join_shell"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 256; }

    Status run(NativeBuildContext& context) const override
    {
        const nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        const ExportShaping& shaping = state->shaping;
        if (shaping.surfacesApart) nativejoin::joinShell(context.scene, shaping.splitByFloor, shaping.maxMeshSlots);
        return {};
    }
};

const NativeStepRegistrar kGlassRegistrar(std::make_unique<LibraryGlassStep>());
const NativeStepRegistrar kPartsRegistrar(std::make_unique<JoinPartsStep>());
const NativeStepRegistrar kShellRegistrar(std::make_unique<JoinShellStep>());

}

}
