#pragma once

#include "../ExportJob.h"
#include "NativeScene.h"

#include <array>
#include <filesystem>
#include <optional>
#include <vector>

namespace plynth {

// 0.7.0 (issue 333). The quality checks of the Blender export (blender/plynth/quality) run in core on a native
// scene, with the same ids, names, wording and limits, so a native export answers the same questions:
//   triangles, naming, transforms, uvs, texel_density, topology (slivers), materials, groups, scale, collision
// The checks of the last build (build_current, build_complete) and of the written files (fbx_scale, kit_file,
// part_collision) are run by the export itself (core/src/native/ExportChecks.h). A check never stops the build: it gives an answer, and the
// export decides what a fail means (Export.h).
struct NativeCheckParams {
    ExportProfile profile = ExportProfile::Unreal;
    long long objectTriangles = kObjectTriangleWarning;
    long long totalTriangles = kTotalTriangleWarning;
    double lowTexelDensity = 256.0;
    double texelWarningRatio = kTexelWarningRatio;
    double texelFailRatio = kTexelFailRatio;
    double boundsTolerance = kBoundsTolerance;
    bool lightmapUvs = false;                          // baked lighting asked for: every mesh needs the second UV set
    std::optional<std::array<double, 3>> wallsMin;     // the walls' bounds the plan gives, for the scale check
    std::optional<std::array<double, 3>> wallsMax;
    // The same bounds with the upright corners rounded, for walls that stand turned. The walls may end anywhere
    // between the two. Missing means the corners stay sharp.
    std::optional<std::array<double, 3>> wallsMinRounded;
    std::optional<std::array<double, 3>> wallsMaxRounded;
    bool wallsLeftOut = false; // a shell only building drops the walls nobody sees, so they may reach less far than the plan says
    // A plain export's files: every object must fall into one of them. Null for a link, whose objects need a send group.
    const std::vector<ExportGroup>* groups = nullptr;
    // Where the measures of each mesh are kept between exports. Empty measures every mesh again.
    std::filesystem::path keptFile;
};

// Every check in order, as QualityCheckResult with phase Scene.
std::vector<QualityCheckResult> runNativeQualityChecks(const NativeScene& scene, const NativeCheckParams& params = {});

}
