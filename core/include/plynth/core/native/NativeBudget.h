#pragma once

#include "../ExportBudget.h"
#include "../ExportBudgetReport.h"
#include "NativeScene.h"

#include <map>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0. What a native export holds, measured from the exported scene against the project's budget (ExportBudget.h): the
// materials, slots, pictures, drawn and unique triangles, the library items, the cost for an engine for the building and
// each floor (PerformanceReport.h), and the weight of the export before and after the lossless cuts (issue 182).

// Where a picture of the export came from, when the project limits texture sizes.
struct NativeTextureSource {
    int width = 0;                               // before a limit made it smaller
    int height = 0;
    std::string partKind;                        // the kind of part whose size limit it streams under, else empty
};

struct NativeBudgetInput {
    const NativeScene* scene = nullptr;          // after the export steps: textures already point into the export
    ExportBudget budget;
    std::string target = "full";
    std::map<std::string, std::string> textureFile; // texture hash to its file inside the export, "Textures/x.png"
    std::map<std::string, long long> ormSourcePixels; // packed picture hash to the pixels of the separate maps it holds
    std::map<std::string, NativeTextureSource> textureSources; // texture hash to its first size
    std::map<std::string, std::string> partKindOfMaterial; // material key to the kind of a picture an export step made for it
    std::vector<PerformanceFloorName> floors;
    int shapingMaxMeshSlots = 0;
    int packedOrm = 0;
    long long ormSavedBytes = 0;
};

ExportBudgetReport measureNativeBudget(const NativeBudgetInput& input);

// The weight of the export: "before" as it would be without sharing equal meshes and packing maps, "after" as written.
// fileBytes is left 0 for the caller to fill with the size of the moved files.
ExportWeight measureNativeWeight(const NativeBudgetInput& input, const ExportBudgetReport& budget);

}
