#include "plynth/core/QualityCheck.h"

#include <utility>

namespace plynth {

// Stub until the quality check stream: a full score with no findings.
QualityScore scoreExport(const ExportReport& report, const ExportMaterialSet& materials, const QualityTarget& target)
{
    (void)report;
    (void)materials;
    QualityScore score;
    score.target = target.id;
    return score;
}

Json qualityScoreToJson(const QualityScore& score)
{
    Json findings = Json::array();
    for (const QualityFinding& f : score.findings) {
        Json entry = Json::object();
        entry["code"] = f.code;
        entry["severity"] = f.severity;
        entry["message"] = f.message;
        entry["fix"] = f.fix;
        findings.push_back(std::move(entry));
    }
    Json out = Json::object();
    out["score"] = score.score;
    out["target"] = score.target;
    out["findings"] = std::move(findings);
    return out;
}

}
