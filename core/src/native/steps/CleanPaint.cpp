#include "ExportState.h"

#include "plynth/core/Project.h"
#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace {

// An engine reads one colour layer of a mesh: the painted weathering when it has some, else the baked wear. In a building
// with weathering its materials take that layer for paint, so for a link every mesh with only the baked wear gets a clean
// painted layer. It runs after the steps that add meshes and give them the neutral wear.
class CleanPaintStep final : public NativeStep {
public:
    std::string_view id() const override { return "clean_paint"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 280; }

    Status run(NativeBuildContext& context) const override
    {
        const nativeexport::State* state = nativeexport::g_state;
        const Project* project = context.input != nullptr ? context.input->project : nullptr;
        if (!state || !state->link || project == nullptr || !project->settings.look.weathering) return {};
        std::vector<NativeMesh>& meshes = context.scene.meshes;
        tbb::parallel_for(std::size_t(0), meshes.size(), [&](std::size_t m) {
            NativeMesh& mesh = meshes[m];
            if (mesh.colours.empty() || !mesh.weathering.empty()) return;
            mesh.weathering.assign(mesh.positions.size(), Float4{0.0f, 0.0f, 0.0f, 1.0f});
            setMeshHash(mesh);
        });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<CleanPaintStep>());

}

}
