#pragma once

#include "Export.h"
#include "ExportMaterials.h"
#include "QualityTargets.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The quality check of the last export against the project's quality target (issue 120, plan 0.4.1). It reads the
// export report and the materials file, never flags a texture size under a target without caps, and suggests
// lossless fixes first (pack ORM, share materials and textures, remove duplicates). Making textures smaller is only
// named for a target with a cap, and a trim sheet only as a later option. "plynth check" and the Quality check part
// of the Export window both show it.
//
// Finding codes, each at most once, in this order before they are sorted by severity (error, warning, info):
//   texture_memory       info: what the textures take in engine memory
//   other_target         info: the last export was made for another target
//   not_written          info: the last export wrote no files, so textures and lightmaps were not measured
//   pack_orm             occlusion, roughness and metallic are separate maps; warning when the target packs
//   duplicate_textures   info: textures of the same size to the byte, probably copies
//   share_materials      info: materials with the same maps and values
//   material_count       more building materials than the target allows
//   draw_calls           more mesh slots than the target's guide (kDrawCallsPerMaterial for each material)
//   triangles            more drawn triangles than the target allows
//   heavy_items          items whose one placement has more triangles than the target allows
//   neutral_materials    warning: surfaces that show the neutral look and have no textures
//   missing_pbr_maps     warning: materials without a base colour, normal or roughness map
//   material_albedo      warning: a plain base colour too dark or too bright for its kind (sRGB 30 to 240 for a
//                        non-metal, at least 180 for a metal); textures are not measured
//   material_metallic    warning: a plain metallic value between 0.1 and 0.9
//   material_roughness   warning: a plain roughness under 0.02
//   missing_lightmap_uvs warning: meshes without a lightmap UV map
//   texture_over_cap     warning: textures larger than the target's cap; only for a target with a cap
//   materials_unread     info: the materials file is missing or cannot be read; added last by scoreLastExport
// A count over its limit is a warning, and an error when it is more than twice the limit.

// The guide for draw calls: a target allows this many mesh slots for each material of its budget.
inline constexpr int kDrawCallsPerMaterial = 50;
// A score loses this much for each finding of that severity; info costs nothing. It never goes below 0.
inline constexpr int kScoreErrorCost = 25;
inline constexpr int kScoreWarningCost = 10;

// One thing the check found. severity is "info", "warning" or "error"; fix is one plain sentence, empty for none.
struct ScoreFinding {
    std::string code;
    std::string severity;
    std::string message;
    std::string fix;

    bool operator==(const ScoreFinding&) const = default;
};

struct QualityScore {
    int score = 100; // 0 to 100
    std::string target;
    std::vector<ScoreFinding> findings;

    bool operator==(const QualityScore&) const = default;
};

// Scores one export against a target. An empty materials set leaves out the map checks.
QualityScore scoreExport(const ExportReport& report, const ExportMaterialSet& materials, const QualityTarget& target);

// The score in its file and CLI form: {"score", "target", "findings": [{"code", "severity", "message", "fix"}]}.
Json qualityScoreToJson(const QualityScore& score);

// The score in a few words: "Ready for the target" (90 and up), "Close to the target" (70 and up) or "Needs work".
std::string qualityScoreWords(int score);

// Reads an export's materials file (exportMaterialsToJson) back, without the slots' part. BadFile with where when a
// field is missing or has the wrong type.
ExportMaterialSet exportMaterialSetFromJson(const Json& json, Status& status);

// The check of a project's last export.
struct LastExportScore {
    // NotFound "There is no export yet. Export the project first." when there is no report or it measured
    // nothing; InvalidValue when the target id is not registered (the message lists the targets); the report's
    // own BadFile or CannotRead.
    Status status;
    QualityScore score;
    std::string targetName;   // the checked target's name
    std::string exportTarget; // the target the last export was made for
    bool exported = false;    // the last export wrote its files
};

// Reads export/export_report.json and the materials file it names (looked for in export/), and scores them against
// the target targetId, or the project's target when it is empty. A materials file that is missing or cannot be read
// adds the finding materials_unread and leaves out the map checks.
LastExportScore scoreLastExport(const std::filesystem::path& projectFolder, const ProjectSettings& settings,
                                std::string_view targetId = {});

}
