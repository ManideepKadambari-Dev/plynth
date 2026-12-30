#include "ExportState.h"

#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

#include <set>
#include <vector>

namespace plynth {

namespace {

// For an engine link: every building mesh that has no collision after the build gets a tight box, so nothing a player can
// reach is a ghost. Door and window frames and the far version keep none: a box would close the opening or block the
// ground. A door leaf or window sash does get its box, since it closes its opening on purpose and swings out of the way
// on its hinge. The build already boxes what it knows about; this catches every mesh the later build steps made.
class BoxPartsStep : public NativeStep {
public:
    std::string_view id() const override { return "box_parts"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 40; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        NativeScene& scene = context.scene;
        std::set<std::size_t> moving;
        std::set<std::size_t> placed;
        for (const NativeInstance& inst : scene.instances) {
            if (inst.mesh >= scene.meshes.size()) continue;
            placed.insert(inst.mesh);
            const bool frame = (inst.kind == "door" || inst.kind == "window") && !inst.opening;
            if (frame || inst.kind == "far" || inst.library) moving.insert(inst.mesh);
        }
        std::vector<std::size_t> boxed;
        for (const std::size_t m : placed) {
            NativeMesh& mesh = scene.meshes[m];
            if (moving.count(m) != 0 || mesh.collision != AssemblyCollision::None || mesh.positions.empty()) continue;
            mesh.collision = mesh.hulls.empty() ? AssemblyCollision::Box : AssemblyCollision::Convex;
            boxed.push_back(m);
        }
        tbb::parallel_for(std::size_t(0), boxed.size(), [&](std::size_t i) { setMeshHash(scene.meshes[boxed[i]]); });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<BoxPartsStep>());

}

}
