#include "ExportState.h"

#include "../../FileIo.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeKit.h"

namespace plynth {

namespace {

// Puts the modular kit in the scene of an Unreal send and writes its layout file: the pieces become meshes of the link
// bundle, the placements instances that take the place of the walls, floors, ceilings and stairs they replace. Nothing for
// a plain export, or when the send has no kit.
class KitStep : public NativeStep {
public:
    std::string_view id() const override { return "kit"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 250; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link || !state->kit) return {};
        NativeScene& scene = context.scene;
        const NativeKitAdded added = addKitToScene(scene, *state->kit, state->kitOptions);
        if (!added.status.ok()) return added.status;
        const std::string layoutName = scene.building + std::string(kKitLayoutSuffix);
        const std::string kitFile = scene.building + std::string(kKitFileSuffix);
        const std::string text = nativeKitLayoutText(*state->kit, state->projectName, kitFile);
        if (const Status written = fileio::writeAtomic(state->staging / pathFromUtf8(layoutName), text); !written.ok()) return written;
        state->kitWritten = true;
        state->kitFile = kitFile;
        state->kitLayoutName = layoutName;
        state->kitMerged = added.merged;
        state->kitPieces = added.pieces;
        state->kitPlacements = added.placements;
        state->kitTriangles = added.triangles;
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<KitStep>());

}

}
