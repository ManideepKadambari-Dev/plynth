#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// One opening to cut into a kit piece's solid, with the slot its cut faces take.
struct KitCutOpening {
    const OpeningBuild* opening = nullptr;
    std::string slot;
};

// Cuts the openings whose cutter reaches a closed solid out of it. An opening that does not touch the solid is left
// alone. The cut faces take their UVs from the world plane they face. False, with out untouched, when the solid cannot
// be read as one closed shape. failed holds the ids of openings whose cut was refused.
bool cutKitSolid(const NativeMesh& solid, const std::vector<KitCutOpening>& openings, NativeMesh& out, std::vector<Id>& failed);

}
