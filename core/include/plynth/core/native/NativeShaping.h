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
    // A plain export's levels: every solid mesh of 200 triangles or more gets one of half and one of a quarter of them,
    // whatever nanite and lodCount say, since the engine that reads the file may have no Nanite. Glass and decals get none.
    bool plainLods = false;
    bool farMesh = false;              // make the far version
    FarProxyBudget farBudget;          // its triangle limit and swap distance
    std::string stem;                  // the building's file stem, the far mesh is "<stem>_Far"
};

}
