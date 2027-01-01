#include "ExportState.h"
#include "PartFaces.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativePartSlots.h"
#include "plynth/core/native/SceneMaterials.h"

#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace plynth {

namespace {

constexpr int kPartSlotsOrder = 251; // after the kit is in, before a send joins the parts and the shell

// True for an object whose slots are the building's own.
bool takesPartSlots(const NativeInstance& instance)
{
    static const std::set<std::string> others{"item", "dressing", "kit", "far", "exterior", "collision", "light", "generator"};
    // The walls and floors joined from kit pieces show the slots the kit's layout names.
    if (instance.object.ends_with("_Kit")) return false;
    return !instance.library && others.count(instance.kind) == 0 && instance.group != "far" && instance.group != "exterior" && !instance.object.empty();
}

// The object each instance was cut from: the glass and the inside half of an object belong to it.
std::vector<std::string> wholeObjects(const NativeScene& scene)
{
    std::set<std::string> names;
    for (const NativeInstance& instance : scene.instances) names.insert(instance.object);
    std::vector<std::string> out;
    for (const NativeInstance& instance : scene.instances) {
        std::string name = instance.object;
        for (bool cut = true; cut;) {
            cut = false;
            for (const std::string_view ending : {std::string_view("_Glass"), std::string_view("_Inside")}) {
                if (name.size() <= ending.size() || name.compare(name.size() - ending.size(), ending.size(), ending) != 0) continue;
                const std::string whole = name.substr(0, name.size() - ending.size());
                if (names.count(whole) == 0) continue;
                name = whole;
                cut = true;
            }
        }
        out.push_back(std::move(name));
    }
    return out;
}

Vec3 placed(const NativeMatrix& m, const Float3& p)
{
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13], m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}

double determinantOf(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

// The part slot of each triangle of a list of indices, -1 for one that keeps its shared slot, and its area.
std::vector<int> entriesOf(const nativekit::PartFaces& faces, const NativeMesh& mesh, const NativeMatrix& transform, const std::vector<std::uint32_t>& indices,
                           const std::vector<std::string>& slots, std::vector<double>& areas)
{
    const bool mirrored = determinantOf(transform) < 0.0;
    std::vector<int> out(slots.size(), -1);
    areas.assign(slots.size(), 0.0);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, slots.size(), 512), [&](const tbb::blocked_range<std::size_t>& range) {
        for (std::size_t t = range.begin(); t < range.end(); ++t) {
            const Vec3 a = placed(transform, mesh.positions[indices[t * 3]]);
            Vec3 b = placed(transform, mesh.positions[indices[t * 3 + 1]]);
            Vec3 c = placed(transform, mesh.positions[indices[t * 3 + 2]]);
            if (mirrored) std::swap(b, c);
            out[t] = faces.entryOf(a, b, c, slots[t]);
            areas[t] = nativekit::length(nativekit::cross(b - a, c - a)) / 2.0;
        }
    });
    return out;
}

// The shared slot a part slot shows: the one with the most area among its faces, the first by name on a tie.
std::string mostShown(const std::map<std::string, double>& areaOfSlot)
{
    std::string best;
    double most = -1.0;
    for (const auto& [slot, area] : areaOfSlot) {
        if (area > most + 1e-12) {
            most = area;
            best = slot;
        }
    }
    return best;
}

}

BuiltSlots nativeBuiltSlots(const NativeScene& scene)
{
    BuiltSlots out;
    const SceneMaterials shown(scene);
    const std::vector<std::string> whole = wholeObjects(scene);
    std::map<std::string, std::size_t> placeOf;
    std::set<std::string> ofAssets;
    std::set<std::string> listed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& instance = scene.instances[i];
        if (!takesPartSlots(instance) || instance.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        const auto [at, fresh] = placeOf.emplace(whole[i], out.objects.size());
        if (fresh) out.objects.push_back({whole[i], {}});
        std::vector<std::string>& slots = out.objects[at->second].slotNames;
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const std::string& slot = mesh.submeshes[s].slot;
            if (slot.empty()) continue;
            if (std::find(slots.begin(), slots.end(), slot) == slots.end()) slots.push_back(slot);
            const std::size_t material = shown.ofInstance(instance, mesh, s);
            if (material == SceneMaterials::kNone) continue;
            const NativeMaterial& look = scene.materials[material];
            if (isAssetMaterial(look)) ofAssets.insert(whole[i]);
            if (!listed.insert(slot).second) continue;
            BuiltMaterial entry;
            entry.name = slot;
            entry.material = look.library;
            entry.surface = look.surface;
            out.materials.push_back(std::move(entry));
        }
    }
    std::erase_if(out.objects, [&](const BuiltObjectSlots& o) { return ofAssets.count(o.object) != 0; });
    return out;
}

NativePartSlotsMade namePartSlots(NativeScene& scene, const Project& built, const NativePartSlotOptions& options)
{
    NativePartSlotsMade made;
    const BuiltSlots slots = nativeBuiltSlots(scene);
    made.info = partSlots(built.plan, slots.materials, slots.objects);
    std::map<std::string, std::vector<std::size_t>> entriesOfObject;
    for (std::size_t i = 0; i < made.info.size(); ++i) entriesOfObject[made.info[i].object].push_back(i);
    if (!entriesOfObject.empty()) {
        std::optional<BuildPlan> own;
        if (options.plan == nullptr) own = makeBuildPlan(built, BuildAssetSource{});
        const BuildPlan& plan = own ? *own : *options.plan;
        const std::vector<std::string> whole = wholeObjects(scene);
        std::map<std::string, std::string> kindOf;
        for (const NativeInstance& instance : scene.instances) kindOf.emplace(instance.object, instance.kind);

        // The instances of each mesh by the object they are of. An instance that keeps its slots counts as an object of its own.
        std::vector<std::map<std::string, std::vector<std::size_t>>> usersOf(scene.meshes.size());
        for (std::size_t i = 0; i < scene.instances.size(); ++i) {
            const NativeInstance& instance = scene.instances[i];
            if (instance.mesh >= usersOf.size()) continue;
            const bool takes = takesPartSlots(instance) && entriesOfObject.count(whole[i]) != 0;
            usersOf[instance.mesh][takes ? whole[i] : std::string()].push_back(i);
        }
        const SceneMaterials shown(scene);
        std::set<std::string> reported;
        const std::size_t meshes = scene.meshes.size();
        std::set<std::string> taken;
        for (const NativeMesh& mesh : scene.meshes) taken.insert(mesh.name);
        for (std::size_t m = 0; m < meshes; ++m) {
            const std::map<std::string, std::vector<std::size_t>>& users = usersOf[m];
            if (users.empty() || (users.size() > 1 && !options.ownMeshes)) continue;
            const NativeMesh shared = scene.meshes[m];
            bool first = users.count(std::string()) == 0; // the first object keeps the mesh when nothing else needs it as it is
            // The object the mesh has its name from keeps it, or that object's own copy would have the same name.
            const std::string prefix = (shared.name.rfind("SM_", 0) == 0 ? "SM_" : "") + scene.building + "_";
            std::vector<std::pair<std::string, std::vector<std::size_t>>> ordered(users.begin(), users.end());
            std::stable_partition(ordered.begin(), ordered.end(), [&](const auto& user) {
                return !user.first.empty() && prefix + scene.instances[user.second.front()].object == shared.name;
            });
            for (const auto& [object, list] : ordered) {
                if (object.empty()) continue;
                const NativeInstance lead = scene.instances[list.front()];
                const std::vector<std::size_t>& entries = entriesOfObject.at(object);
                std::vector<PartMatch> matches;
                for (const std::size_t e : entries) matches.push_back(made.info[e].match);
                const nativekit::PartFaces faces(plan, kindOf.count(object) != 0 ? kindOf.at(object) : lead.kind, lead.floor, nativekit::roofIndexOf(object), matches);

                NativeMesh mesh = shared;
                const std::vector<std::string> before = nativekit::triangleSlots(mesh);
                std::vector<double> areas;
                const std::vector<int> chosen = entriesOf(faces, mesh, lead.transform, mesh.indices, before, areas);
                std::map<int, std::map<std::string, double>> areaOf;
                for (std::size_t t = 0; t < chosen.size(); ++t) {
                    if (chosen[t] >= 0) areaOf[chosen[t]][before[t]] += areas[t];
                }
                if (areaOf.empty()) {
                    first = false;
                    continue;
                }
                std::map<int, std::string> nameOf;
                std::map<std::string, std::string> nameOfBase;
                for (const auto& [entry, areaOfSlot] : areaOf) {
                    const PartSlot& slot = made.info[entries[static_cast<std::size_t>(entry)]];
                    const std::string base = mostShown(areaOfSlot);
                    std::size_t material = SceneMaterials::kNone;
                    for (std::size_t s = 0; s < shared.submeshes.size(); ++s) {
                        if (shared.submeshes[s].slot == base) material = shown.ofInstance(lead, shared, s);
                    }
                    if (material == SceneMaterials::kNone) continue; // a face without a material keeps its slot, which a check names
                    nameOf[entry] = slot.name;
                    nameOfBase.emplace(base, slot.name);
                    scene.partSlots.emplace(slot.name, scene.materials[material].key);
                    if (reported.insert(slot.name).second) made.used.push_back({slot.name, base, lead.object, slot.label});
                }
                const auto renamed = [&](const std::vector<int>& picks, const std::vector<std::string>& old, bool full) {
                    std::vector<std::string> names;
                    for (std::size_t t = 0; t < old.size(); ++t) {
                        const auto found = nameOf.find(picks[t]);
                        if (found != nameOf.end()) {
                            names.push_back(found->second);
                            continue;
                        }
                        // A simpler level never shows a slot the full mesh does not have.
                        const auto base = nameOfBase.find(old[t]);
                        const bool there = full || std::find_if(mesh.submeshes.begin(), mesh.submeshes.end(), [&](const NativeSubmesh& s) { return s.slot == old[t]; }) != mesh.submeshes.end();
                        names.push_back(there || base == nameOfBase.end() ? old[t] : base->second);
                    }
                    return names;
                };
                nativekit::rebuildSubmeshes(mesh, renamed(chosen, before, true));
                for (NativeLod& lod : mesh.lods) {
                    NativeMesh level;
                    level.indices = std::move(lod.indices);
                    level.submeshes = std::move(lod.submeshes);
                    const std::vector<std::string> old = nativekit::triangleSlots(level);
                    std::vector<double> unused;
                    nativekit::rebuildSubmeshes(level, renamed(entriesOf(faces, mesh, lead.transform, level.indices, old, unused), old, false));
                    lod.indices = std::move(level.indices);
                    lod.submeshes = std::move(level.submeshes);
                }
                if (!first) {
                    mesh.name = prefix + lead.object;
                    for (int n = 2; !taken.insert(mesh.name).second; ++n) mesh.name = prefix + lead.object + "_" + std::to_string(n);
                    made.copies.emplace_back(shared.name, mesh.name);
                }
                setMeshHash(mesh);

                // The materials the instances named, on the slots that kept their names.
                std::vector<std::vector<std::string>> materials;
                for (const std::size_t i : list) {
                    std::vector<std::string> own;
                    const std::vector<std::string>& old = scene.instances[i].materials;
                    for (const NativeSubmesh& sub : mesh.submeshes) {
                        std::string key;
                        for (std::size_t s = 0; s < shared.submeshes.size() && s < old.size(); ++s) {
                            if (shared.submeshes[s].slot == sub.slot) key = old[s];
                        }
                        own.push_back(std::move(key));
                    }
                    if (std::all_of(own.begin(), own.end(), [](const std::string& k) { return k.empty(); })) own.clear();
                    materials.push_back(std::move(own));
                }
                std::size_t at = m;
                if (first) {
                    scene.meshes[m] = std::move(mesh);
                } else {
                    at = scene.meshes.size();
                    scene.meshes.push_back(std::move(mesh));
                }
                first = false;
                for (std::size_t k = 0; k < list.size(); ++k) {
                    scene.instances[list[k]].mesh = at;
                    scene.instances[list[k]].materials = std::move(materials[k]);
                }
            }
        }
        std::sort(made.used.begin(), made.used.end(), [](const UsedPartSlot& a, const UsedPartSlot& b) { return a.name < b.name; });
    }
    return made;
}

namespace {

// Gives every wall face and building part a slot of its own. Without the plan of the build the slots stay shared.
class PartSlotsStep final : public NativeStep {
public:
    std::string_view id() const override { return "part_slots"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kPartSlotsOrder; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->built) return {};
        NativePartSlotOptions options;
        options.ownMeshes = !state->link;
        options.plan = state->builtPlan;
        NativePartSlotsMade made = namePartSlots(context.scene, *state->built, options);
        // A copy has the lightmap UVs of the mesh it was made of.
        for (const auto& [from, to] : made.copies) {
            if (state->facts.lightmapped.count(from) != 0) state->facts.lightmapped.insert(to);
        }
        state->partSlots = std::move(made.used);
        state->partInfo = std::move(made.info);
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<PartSlotsStep>());

}

}
