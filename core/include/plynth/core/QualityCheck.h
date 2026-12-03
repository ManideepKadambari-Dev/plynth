#pragma once

#include "Export.h"
#include "ExportMaterials.h"
#include "QualityTargets.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The quality check of the last export against the project's quality target (issue 120, plan 0.4.1). It reads the
// export report and the materials file, never flags a texture size under a target without caps, and suggests
// lossless fixes first (pack ORM, share materials and textures, remove duplicates).

// One thing the check found. severity is "info", "warning" or "error"; fix is one plain sentence, empty for none.
struct QualityFinding {
    std::string code;
    std::string severity;
    std::string message;
    std::string fix;

    bool operator==(const QualityFinding&) const = default;
};

struct QualityScore {
    int score = 100; // 0 to 100
    std::string target;
    std::vector<QualityFinding> findings;

    bool operator==(const QualityScore&) const = default;
};

// Scores one export against a target.
QualityScore scoreExport(const ExportReport& report, const ExportMaterialSet& materials, const QualityTarget& target);

// The score in its file and CLI form: {"score", "target", "findings": [{"code", "severity", "message", "fix"}]}.
Json qualityScoreToJson(const QualityScore& score);

}
