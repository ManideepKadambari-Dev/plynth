#include "CollisionRules.h"
#include "ExportState.h"
#include "MeshShapes.h"

#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

#include <cstddef>
#include <memory>
#include <set>
#include <vector>

namespace plynth {

namespace {

// For an engine link: a building mesh the build gave no collision gets convex shapes that follow it, so nothing solid a
// player can reach is a ghost and no opening in it is closed. The kinds whose rule says none (CollisionRules.h), door and
// window frames, the far version and library assets are left as they are. A door leaf or window sash always gets one
// box, or its asset's own shapes, since it closes its opening on purpose and swings out of the way on its hinge.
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
        std::set<std::size_t> left;
        std::set<std::size_t> placed;
        std::set<std::size_t> leaves;
        for (const NativeInstance& inst : scene.instances) {
            if (inst.mesh >= scene.meshes.size()) continue;
            placed.insert(inst.mesh);
            if (inst.opening) leaves.insert(inst.mesh);
            const bool frame = (inst.kind == "door" || inst.kind == "window") && !inst.opening;
            const nativecollision::CollisionRule* rule = nativecollision::findCollisionRule(inst.kind);
            const bool none = rule && rule->made == nativecollision::MadeCollision::None;
            if (frame || none || inst.kind == "far" || inst.library) left.insert(inst.mesh);
        }
        std::vector<std::size_t> bare;
        for (const std::size_t m : placed) {
            const NativeMesh& mesh = scene.meshes[m];
            if (left.count(m) == 0 && mesh.collision == AssemblyCollision::None && !mesh.positions.empty()) bare.push_back(m);
        }
        tbb::parallel_for(std::size_t(0), bare.size(), [&](std::size_t i) {
            NativeMesh& mesh = scene.meshes[bare[i]];
            if (mesh.hulls.empty() && leaves.count(bare[i]) == 0) mesh.hulls = nativecollision::followShapes(mesh);
            if (!mesh.hulls.empty()) mesh.collision = AssemblyCollision::Ucx;
            else if (leaves.count(bare[i]) != 0) mesh.collision = AssemblyCollision::Box;
            setMeshHash(mesh);
        });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<BoxPartsStep>());

}

}
