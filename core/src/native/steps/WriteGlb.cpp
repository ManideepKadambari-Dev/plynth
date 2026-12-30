#include "ExportState.h"
#include "GlbPictures.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <oneapi/tbb/parallel_for.h>
#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Which group takes an object, by the order the exporter documents (Exporter.h): an exact member, a member of the
// whole kind, the first group whose filters take it, then the group that takes the rest. -1 for none.
int groupOf(const std::vector<ExportGroup>& groups, const NativeInstance& inst)
{
    if (inst.kind == "kit") return -1;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const ExportMember& m : groups[g].members) {
            if (m.kind == inst.kind && m.id == inst.id && !m.id.empty()) return static_cast<int>(g);
        }
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const ExportMember& m : groups[g].members) {
            if (m.kind == inst.kind && m.id.empty()) return static_cast<int>(g);
        }
    }
    const bool anyRest = std::any_of(groups.begin(), groups.end(), [](const ExportGroup& g) { return g.rest; });
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const ExportGroup& group = groups[g];
        if (!group.members.empty()) continue;
        const bool open = group.kinds.empty() && group.ids.empty();
        if (open && anyRest) continue;
        const bool kindOk = group.kinds.empty() || std::find(group.kinds.begin(), group.kinds.end(), inst.kind) != group.kinds.end();
        const bool idOk = group.ids.empty() || std::find(group.ids.begin(), group.ids.end(), inst.id) != group.ids.end();
        if (kindOk && idOk) return static_cast<int>(g);
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        if (groups[g].rest) return static_cast<int>(g);
    }
    return -1;
}

// The scene limited to some instances: the meshes they use and every material.
NativeScene subScene(const NativeScene& scene, const std::vector<std::size_t>& instances)
{
    NativeScene out;
    out.building = scene.building;
    out.materials = scene.materials;
    out.partSlots = scene.partSlots;
    out.floors = scene.floors;
    out.tags = scene.tags;
    std::map<std::size_t, std::size_t> remap;
    std::vector<std::size_t> sources;
    for (const std::size_t i : instances) {
        NativeInstance inst = scene.instances[i];
        const auto found = remap.find(inst.mesh);
        if (found == remap.end()) {
            remap[inst.mesh] = sources.size();
            sources.push_back(inst.mesh);
        }
        inst.mesh = remap[inst.mesh];
        out.instances.push_back(std::move(inst));
    }
    // Meshes are big, so they are copied side by side.
    out.meshes.resize(sources.size());
    tbb::parallel_for(std::size_t(0), sources.size(), [&](std::size_t k) { out.meshes[k] = scene.meshes[sources[k]]; });
    return out;
}

// Writes the GLB files of a plain export, one for each group that got an object. A link writes none here: its meshes
// go out in the link bundle.
class WriteGlbStep : public NativeStep {
public:
    std::string_view id() const override { return "write_glb"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 800; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || state->link) return {};
        const NativeScene& scene = context.scene;
        std::vector<ExportGroup> groups = state->groups;
        if (groups.empty()) {
            ExportGroup all;
            all.id = "building";
            all.name = scene.building;
            all.file = scene.building + ".glb";
            groups.push_back(all);
        }
        std::vector<std::vector<std::size_t>> taken(groups.size());
        for (std::size_t i = 0; i < scene.instances.size(); ++i) {
            const int g = state->groups.empty() ? 0 : groupOf(groups, scene.instances[i]);
            if (g >= 0) taken[static_cast<std::size_t>(g)].push_back(i);
        }
        std::error_code ec;
        fs::create_directories(state->staging, ec);
        for (std::size_t g = 0; g < groups.size(); ++g) {
            if (taken[g].empty()) {
                state->emptyGroups.push_back(groups[g].id);
                continue;
            }
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
            NativeScene part = subScene(scene, taken[g]);
            if (state->glbMaterials.size() == part.materials.size()) part.materials = state->glbMaterials;
            GlbWriteOptions options;
            options.lods = state->lods;
            fs::path file = pathFromUtf8(groups[g].file);
            file.replace_extension(".glb");
            if (const Status written = nativeglb::writePlainGlb(part, state->staging / file, options, *state); !written.ok()) return written;
            ExportFileOutput out;
            out.group = groups[g].id;
            out.file = pathToUtf8(file);
            out.objects = static_cast<long long>(taken[g].size());
            out.triangles = sceneTriangles(part);
            out.name = groups[g].name;
            state->files.push_back(std::move(out));
            state->objects += static_cast<long long>(taken[g].size());
            state->triangles += sceneTriangles(part);
        }
        if (state->files.empty()) return fail(ErrorCode::InvalidValue, "No object of the building fits a file of the exporter.");
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<WriteGlbStep>());

}

}
