#include "ExportState.h"

#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace {

// With the bake wear choice on, gives every mesh of a link that still has no wear layer the neutral one: the kit pieces and
// what the kit joined into the shell come after the bake. An engine reads a mesh without the layer as white, which would
// show wear over the whole surface. The far version has its own material and needs none.
class WearNeutralStep final : public NativeStep {
public:
    std::string_view id() const override { return "wear_neutral"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 270; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link || !state->bakeWear) return {};
        NativeScene& scene = context.scene;
        std::vector<char> skip(scene.meshes.size(), 0);
        for (const NativeInstance& inst : scene.instances) {
            if (inst.group == "far" && inst.mesh < skip.size()) skip[inst.mesh] = 1;
        }
        tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) {
            NativeMesh& mesh = scene.meshes[m];
            if (skip[m] || mesh.positions.empty() || mesh.colours.size() == mesh.positions.size()) return;
            mesh.colours.assign(mesh.positions.size(), Float4{1.0f, 0.5f, 1.0f, 1.0f});
            setMeshHash(mesh);
        });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<WearNeutralStep>());

}

}
