#include "ExportState.h"
#include "GlbPictures.h"

#include "MeshCut.h"
#include "Zones.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeBuild.h"

#include "../../FileIo.h"
#include "Sha1.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kInsideWord = "_Inside";
constexpr std::string_view kExteriorWord = "_Exterior";

bool isShellKind(const std::string& kind)
{
    return kind == "walls" || kind == "floor" || kind == "ceiling" || kind == "slab" || kind == "roof" || kind == "stair";
}

// The materials of an instance for a piece cut from its mesh: each slot of the piece keeps the material the whole mesh had
// for it.
std::vector<std::string> materialsFor(const NativeMesh& whole, const std::vector<std::string>& materials, const NativeMesh& piece)
{
    if (materials.empty()) return {};
    std::vector<std::string> out;
    for (const NativeSubmesh& sub : piece.submeshes) {
        std::string chosen;
        for (std::size_t s = 0; s < whole.submeshes.size() && s < materials.size(); ++s) {
            if (whole.submeshes[s].slot == sub.slot) chosen = materials[s];
        }
        out.push_back(chosen);
    }
    return out;
}

void addTag(NativeInstance& inst, const std::string& tag)
{
    if (std::find(inst.tags.begin(), inst.tags.end(), tag) == inst.tags.end()) inst.tags.push_back(tag);
}

// The material of the back planes: dark and rough, left free for a fake interior to take over.
NativeMaterial backMaterial()
{
    NativeMaterial m;
    m.key = std::string(nativezone::kBackSlot);
    m.slot = m.key;
    m.baseColour = {0.03f, 0.03f, 0.035f, 1.0f};
    m.roughness = 0.9f;
    m.metallic = 0.0f;
    m.tileSize = 1.0;
    Sha1 sha;
    sha.add(m.key);
    sha.add(m.baseColour.data(), sizeof(float) * 4);
    sha.add(&m.roughness, sizeof(float));
    m.hash = sha.finish();
    return m;
}

// Tells the inside of the building from its outside. With the rooms apart switch each mesh that has both kinds of faces is
// cut in two: the outside faces stay in the object, the inside faces go into <name>_Inside. With the outside only switch
// one mesh of every outside face is made, with a back plane in each opening of an outside wall. The faces are told as
// the far version tells what can be seen (Zones.h).
class InteriorSplitStep : public NativeStep {
public:
    std::string_view id() const override { return "interior_split"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 40; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !(state->splitInterior || state->exteriorOnly)) return {};
        NativeScene& scene = context.scene;
        const nativezone::Zones zones = nativezone::classifyZones(scene);
        ExportInteriorSplit stats;
        for (const nativezone::InstanceZone& zone : zones.instances) {
            stats.insideTriangles += zone.insideTriangles;
            stats.outsideTriangles += zone.outsideTriangles;
        }
        stats.insideFaces = stats.insideTriangles;
        stats.outsideFaces = stats.outsideTriangles;
        stats.insideOpenings = zones.insideOpenings;

        const std::string stem = scene.building;
        if (state->exteriorOnly) {
            nativecut::MeshJoin join;
            for (std::size_t i = 0; i < scene.instances.size(); ++i) {
                const nativezone::InstanceZone& zone = zones.instances[i];
                if (!zone.sorted || zone.outsideTriangles == 0) continue;
                // A link's outside only building takes its library parts as components of their own, with the asset's own mesh
                // and materials, by the tag Plynth.Outside.
                if (state->link && scene.instances[i].library) continue;
                std::vector<char> outside(zone.inside.size());
                for (std::size_t t = 0; t < outside.size(); ++t) outside[t] = zone.inside[t] ? 0 : 1;
                join.add(scene.meshes[scene.instances[i].mesh], scene.instances[i].transform, outside);
            }
            const std::vector<nativezone::BackPlane> planes = nativezone::closeOpenings(scene, zones, state->hiddenWalls);
            for (const nativezone::BackPlane& plane : planes) {
                const Float3 n = plane.normal;
                const Float3 a = plane.corner[0];
                const Float3 b = plane.corner[1];
                const Float3 c = plane.corner[2];
                const float cross = ((b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y)) * n.x +
                                    ((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z)) * n.y +
                                    ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * n.z;
                std::array<Float3, 4> q = plane.corner;
                if (cross < 0.0f) std::swap(q[1], q[3]);
                const auto uv = [&](Float3 p) {
                    const float across = p.x * -n.y + p.y * n.x;
                    return Float2{across, p.z};
                };
                const int order[2][3] = {{0, 1, 2}, {0, 2, 3}};
                for (const auto& tri : order) {
                    const Float3 pts[3] = {q[static_cast<std::size_t>(tri[0])], q[static_cast<std::size_t>(tri[1])], q[static_cast<std::size_t>(tri[2])]};
                    const Float2 uvs[3] = {uv(pts[0]), uv(pts[1]), uv(pts[2])};
                    join.addTriangle(std::string(nativezone::kBackSlot), pts, n, uvs);
                }
            }
            if (join.empty()) return fail(ErrorCode::InvalidValue, "The outside only version has no outside faces to write.");
            NativeMesh mesh = join.finish((state->link ? "SM_" : "") + stem + std::string(kExteriorWord));
            mesh.translucent = false;
            setMeshHash(mesh);
            state->exteriorTriangles = meshTriangles(mesh);
            state->exteriorBackPlanes = static_cast<long long>(planes.size());
            if (!planes.empty() &&
                std::none_of(scene.materials.begin(), scene.materials.end(), [](const NativeMaterial& m) { return m.slot == nativezone::kBackSlot; })) {
                scene.materials.push_back(backMaterial());
            }
            if (state->link) {
                NativeInstance inst;
                inst.mesh = addSceneMesh(scene, mesh);
                inst.object = stem + std::string(kExteriorWord);
                inst.kind = "exterior";
                inst.group = "exterior";
                inst.tags = {"Plynth.Exterior"};
                scene.instances.push_back(std::move(inst));
            } else {
                state->exteriorMesh = std::move(mesh);
            }
        }

        if (state->splitInterior) {
            const std::size_t count = zones.instances.size();
            for (std::size_t i = 0; i < count; ++i) {
                const nativezone::InstanceZone& zone = zones.instances[i];
                if (!zone.sorted) continue;
                NativeInstance& inst = scene.instances[i];
                // A library mesh is shared by every building, so a link never cuts one.
                if (state->link && inst.library) continue;
                const bool shell = inst.group == "shell" && isShellKind(inst.kind);
                if (!zone.mixed()) {
                    if (shell) inst.group = zone.allInside() ? "shell_inside" : "shell_outside";
                    continue;
                }
                const NativeMesh whole = scene.meshes[inst.mesh];
                std::vector<char> outsideFaces(zone.inside.size());
                for (std::size_t t = 0; t < outsideFaces.size(); ++t) outsideFaces[t] = zone.inside[t] ? 0 : 1;
                NativeMesh outsidePart = nativecut::pickTriangles(whole, outsideFaces);
                NativeMesh insidePart = nativecut::pickTriangles(whole, zone.inside);
                insidePart.name = whole.name + std::string(kInsideWord);
                setMeshHash(insidePart);
                NativeInstance twin = inst;
                twin.materials = materialsFor(whole, inst.materials, insidePart);
                inst.materials = materialsFor(whole, inst.materials, outsidePart);
                inst.mesh = addSceneMesh(scene, std::move(outsidePart));
                twin.mesh = addSceneMesh(scene, std::move(insidePart));
                twin.object += std::string(kInsideWord);
                twin.interior = true;
                if (shell) {
                    inst.group = "shell_outside";
                    twin.group = "shell_inside";
                }
                scene.instances.push_back(std::move(twin));
                stats.splitObjects += 1;
            }
        }
        // The parts and openings the engine sorts into the inside and outside versions of the building.
        for (std::size_t i = 0; i < scene.instances.size() && i < zones.instances.size(); ++i) {
            const nativezone::InstanceZone& zone = zones.instances[i];
            NativeInstance& inst = scene.instances[i];
            if (!zone.sorted) continue;
            if ((inst.kind == "door" || inst.kind == "window") && zone.allInside()) addTag(inst, "Plynth.Inside");
            if (inst.group == "props" && inst.kind != "item") addTag(inst, "Plynth.Outside");
        }
        state->interiorSplit = std::move(stats);
        return {};
    }
};

// Writes the outside only version of a plain export: <Stem>_Exterior.glb and its data file <stem>_exterior.json. A link
// carries it as a mesh of its bundle instead.
class ExteriorWriteStep : public NativeStep {
public:
    std::string_view id() const override { return "exterior_only"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 810; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || state->link || !state->exteriorMesh) return {};
        const NativeScene& source = context.scene;
        NativeScene scene;
        scene.building = source.building;
        scene.materials = state->glbMaterials.size() == source.materials.size() ? state->glbMaterials : source.materials;
        scene.floors = source.floors;
        scene.tags = source.tags;
        NativeInstance inst;
        scene.meshes.push_back(*state->exteriorMesh);
        inst.mesh = 0;
        inst.object = state->exteriorMesh->name;
        inst.kind = "exterior";
        inst.group = "exterior";
        scene.instances.push_back(inst);
        const std::string fileName = state->exteriorMesh->name + ".glb";
        const std::string dataName = source.building + "_exterior.json";
        std::error_code ec;
        fs::create_directories(state->staging, ec);
        if (const Status written = nativeglb::writePlainGlb(scene, state->staging / pathFromUtf8(fileName), GlbWriteOptions{}, *state); !written.ok()) return written;
        const NativeMesh& mesh = scene.meshes[0];
        nlohmann::ordered_json entry = nlohmann::ordered_json::object();
        entry["name"] = mesh.name;
        entry["triangles"] = meshTriangles(mesh);
        entry["hash"] = mesh.hash;
        nlohmann::ordered_json slots = nlohmann::ordered_json::array();
        for (const std::string& slot : meshSlotNames(mesh)) slots.push_back(slot);
        entry["slot_names"] = slots;
        entry["translucent"] = mesh.translucent;
        entry["collision"] = "none";
        nlohmann::ordered_json doc = nlohmann::ordered_json::object();
        doc["format"] = "plynth-export-exterior";
        doc["version"] = 1;
        doc["unit"] = "m";
        doc["file"] = fileName;
        doc["back_planes"] = state->exteriorBackPlanes;
        doc["meshes"] = nlohmann::ordered_json::array({entry});
        if (const Status written = fileio::writeAtomic(state->staging / pathFromUtf8(dataName), doc.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n");
            !written.ok()) {
            return written;
        }
        state->exteriorFileName = fileName;
        state->exteriorDataName = dataName;
        return {};
    }
};

const NativeStepRegistrar splitRegistrar(std::make_unique<InteriorSplitStep>());
const NativeStepRegistrar writeRegistrar(std::make_unique<ExteriorWriteStep>());

}

}
