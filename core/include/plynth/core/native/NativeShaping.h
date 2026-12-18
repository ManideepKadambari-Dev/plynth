#pragma once

#include "../BudgetChoices.h"
#include "../ExportBudget.h"

#include <string>

namespace plynth {

// What an export asks of the LOD and far version steps of the Export phase. Each build context holds its own copy, so
// two exports or two tests never share it.
struct NativeExportShaping {
    bool lods = false;                 // the export's lods switch or the Unreal profile
    bool nanite = true;                // true: only see-through meshes get LODs, the engine draws the rest with Nanite
    int lodCount = kDefaultLodCount;   // at most this many levels for a mesh
    bool farMesh = false;              // make the far version
    FarProxyBudget farBudget;          // its triangle limit and swap distance
    std::string stem;                  // the building's file stem, the far mesh is "<stem>_Far"
};

}
