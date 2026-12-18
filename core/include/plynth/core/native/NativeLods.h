#pragma once

#include "../BudgetChoices.h"
#include "../ExportBudget.h"
#include "NativeBuild.h"

#include <string>
#include <vector>

namespace plynth {

// 0.7.0 (issue 331). Export LODs and the far version of a native scene, made with meshoptimizer. They are called by
// the Export phase steps "lods" and "far_proxy" (core/src/native/steps), which read NativeExportShaping, and can be
// called directly by the export. Level 0 is never touched: a LOD only adds NativeMesh::lods that share the mesh's
// vertices.

// What the export asks for. The steps use the global below; runNativeExport sets it before it runs the Export phase
// and puts it back afterwards.
struct NativeExportShaping {
    bool lods = false;                 // the export's lods switch or the Unreal profile
    bool nanite = true;                // true: only see-through meshes get LODs, the engine draws the rest with Nanite
    int lodCount = kDefaultLodCount;   // at most this many levels for a mesh
    bool farMesh = false;              // make the far version
    FarProxyBudget farBudget;          // its triangle limit and swap distance
    std::string stem;                  // the building's file stem, the far mesh is "<stem>_Far"
};

NativeExportShaping& nativeExportShaping();

// What the LOD pass did.
struct NativeLodEntry {
    std::string mesh;
    std::string kind;                  // "translucent", "furniture", "mixed" or "solid"
    std::vector<long long> triangles;  // level 0 first, then each level kept
};

struct NativeLodReport {
    int meshes = 0;                    // meshes that got levels
    int levels = 0;                    // levels made in all
    std::vector<NativeLodEntry> entries;
    std::vector<std::string> mixed;    // meshes with see-through and solid faces, left alone
};

// Adds NativeMesh::lods to the meshes that want them (see-through ones, and with nanite false every mesh except the
// mixed ones). Rebuilds the mesh hashes. Runs on all cores.
NativeLodReport makeNativeLods(NativeScene& scene, const NativeExportShaping& shaping, unsigned threads = 0);

// Makes the far version: the shell and the doors and windows from outside (no interior pieces), each opening closed
// with a flat back plane, the underside dropped, simplified to the budget's triangle limit, added to the scene as
// the mesh "<stem>_Far" with one instance of kind "far" that shows from the budget's distance. plan, when given,
// closes the openings. Its baked picture and window glow are not made here. Returns the triangles of the far mesh,
// 0 when there was nothing to make it from.
long long makeNativeFarMesh(NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping);

}
