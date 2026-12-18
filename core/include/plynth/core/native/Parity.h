#pragma once

#include "../Status.h"
#include "NativeScene.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// 0.7.0 (issue 332). The parity harness: one plan built both ways, the Blender export written as GLB and the native
// scene, compared part kind by part kind. Native stays "Native (preview)" and Blender the default until every kind
// passes on every parity sample. Pictures of both come from the same renderer (the Blender task
// "render_glb_views", Eevee, the same fixed cameras and light), so only the geometry and materials differ.
// "plynth parity <project>" runs it and prints parityReportToJson.

// Limits. A check passes at or under its limit (the silhouette at or over). Owner to confirm the values.
struct ParityLimits {
    double boundsMetres = 0.001;       // each axis of each kind's bounds
    double hausdorffMetres = 0.002;    // symmetric, sampled on the surfaces of each kind
    double triangleRatio = 0.10;       // |native - blender| / blender per kind; bevels may differ a little
    double uvOverlap = 0.0;            // overlap share of uv1 when lightmap UVs are made
    double texelDensityRatio = 0.05;   // material UV metres per texture repeat, per slot
    double pictureDifference = 0.02;   // mean perceptual difference (0 to 1) per camera
    double silhouette = 0.995;         // intersection over union of the coverage masks per camera
    double hardEdges = 0.02;           // share of edges above 30 degrees that differ

    bool operator==(const ParityLimits&) const = default;
};

// One fixed camera, from the building's bounds so both builds get the same.
struct ParityCamera {
    std::string name;                  // "front", "back", "left", "right", "top", "corner", "inside_<floor id>"
    Vec3 position;
    Vec3 target;
    double fovDegrees = 50.0;
};

std::vector<ParityCamera> parityCameras(const NativeScene& scene);

struct ParityCheck {
    std::string check;                 // "counts", "bounds", "hausdorff", "uv_overlap", "texel_density",
                                       // "picture", "silhouette", "hard_edges"
    std::string kind;                  // plynth_kind, or the camera name for picture checks
    double value = 0.0;
    double limit = 0.0;
    bool passed = false;
    std::string message;               // one plain sentence
};

struct ParityReport {
    bool passed = false;
    std::vector<ParityCheck> checks;
    std::vector<std::string> passedKinds;  // kinds whose every check passed
    std::vector<std::string> failedKinds;
};

// Compares the geometry of two scenes kind by kind: counts, bounds, Hausdorff, UV overlap, texel density, hard edges.
ParityReport compareScenes(const NativeScene& blender, const NativeScene& native, const ParityLimits& limits = {});

// Compares two pictures of one camera (same size PNGs) and adds the picture and silhouette checks to report.
Status comparePictures(const std::filesystem::path& blenderPicture, const std::filesystem::path& nativePicture,
                       std::string_view camera, const ParityLimits& limits, ParityReport& report);

// {"passed", "checks": [{"check", "kind", "value", "limit", "passed", "message"}], "passed_kinds", "failed_kinds"}.
Json parityReportToJson(const ParityReport& report);

}
