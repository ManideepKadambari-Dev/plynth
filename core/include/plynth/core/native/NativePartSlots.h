#pragma once

#include "../PartSlots.h"
#include "../Project.h"
#include "NativeScene.h"

#include <string>
#include <utility>
#include <vector>

namespace plynth {

// One material slot for every wall face and building part of a native export (PartSlots.h, issue 70). The build keeps its
// shared slots; the export's part slots step gives each part a slot of its own that shows the same material until somebody
// changes it.

// The objects of a scene with their slots, and the material or neutral surface each slot shows: what partSlots reads. Library
// assets, kit pieces, the far version and pieces that show an asset's materials keep their own slots and are left out.
BuiltSlots nativeBuiltSlots(const NativeScene& scene);

struct NativePartSlotOptions {
    // A mesh several objects share, such as two equal windows, becomes one mesh for each, so every part has its own slots. Off
    // for an engine link, where the shared mesh is drawn as instances: it keeps the shared slots.
    bool ownMeshes = true;
    // The building's plan without library assets, when it is known already. Worked out from built when null.
    const BuildPlan* plan = nullptr;
};

struct NativePartSlotsMade {
    std::vector<UsedPartSlot> used; // the slots that got a face, by name
    std::vector<PartSlot> info;     // what each of the building's part slots stands for
    std::vector<std::pair<std::string, std::string>> copies; // each new mesh made of a shared one: the shared name, its own
};

// Names the slots of the scene's meshes and fills NativeScene::partSlots. built is the project with the plan the scene was
// built from.
NativePartSlotsMade namePartSlots(NativeScene& scene, const Project& built, const NativePartSlotOptions& options);

}
