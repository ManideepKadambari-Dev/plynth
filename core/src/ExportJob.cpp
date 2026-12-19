#include "plynth/core/ExportJob.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/Plan.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <limits>

namespace plynth {

namespace fs = std::filesystem;

// The hidden face gap stays below the thinnest slab, so the top and bottom of a slab never count as touching
// (issue 287).
static_assert(kHiddenFaceGap < kMinSlabThickness);

// "pass", "warning", "fail", "skipped" or "error".
std::string_view qualityStatusName(QualityStatus status)
{
    switch (status) {
    case QualityStatus::Pass: return "pass";
    case QualityStatus::Warning: return "warning";
    case QualityStatus::Fail: return "fail";
    case QualityStatus::Skipped: return "skipped";
    case QualityStatus::Error: return "error";
    }
    return "pass";
}

// The status with this name. Empty when unknown.
std::optional<QualityStatus> qualityStatusFromName(std::string_view name)
{
    for (const QualityStatus s : {QualityStatus::Pass, QualityStatus::Warning, QualityStatus::Fail, QualityStatus::Skipped,
                                  QualityStatus::Error}) {
        if (qualityStatusName(s) == name) return s;
    }
    return std::nullopt;
}

// "scene" or "file".
std::string_view qualityPhaseName(QualityPhase phase)
{
    return phase == QualityPhase::File ? "file" : "scene";
}

// The phase with this name. Empty when unknown.
std::optional<QualityPhase> qualityPhaseFromName(std::string_view name)
{
    if (name == "scene") return QualityPhase::Scene;
    if (name == "file") return QualityPhase::File;
    return std::nullopt;
}

// "plain" or "unreal".
std::string_view exportProfileName(ExportProfile profile)
{
    return profile == ExportProfile::Unreal ? "unreal" : "plain";
}

// The profile with this name. Empty when unknown.
std::optional<ExportProfile> exportProfileFromName(std::string_view name)
{
    if (name == "plain") return ExportProfile::Plain;
    if (name == "unreal") return ExportProfile::Unreal;
    return std::nullopt;
}

// The world bounds of every wall of the project.
std::optional<ExportBounds> expectedWallBounds(const Project& project)
{
    const std::vector<double> levels = floorElevations(project.plan);
    constexpr double inf = std::numeric_limits<double>::infinity();
    ExportBounds bounds{{inf, inf, inf}, {-inf, -inf, -inf}};
    bool any = false;
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        for (const WallSolid& solid : wallSolids(project.plan.floors[i])) {
            const double low = levels[i] + solid.bottom;
            const double high = levels[i] + solid.height;
            for (std::size_t i2 = 0; i2 < solid.outline.points.size(); ++i2) {
                const Vec2 p = solid.outline.points[i2];
                bounds.min = {std::min(bounds.min.x, p.x), std::min(bounds.min.y, p.y), std::min(bounds.min.z, low)};
                bounds.max = {std::max(bounds.max.x, p.x), std::max(bounds.max.y, p.y), std::max(bounds.max.z, high)};
                if (i2 < solid.outline.slope.size()) {
                    const Vec2 top{p.x + solid.outline.slope[i2].x * solid.height, p.y + solid.outline.slope[i2].y * solid.height};
                    bounds.min = {std::min(bounds.min.x, top.x), std::min(bounds.min.y, top.y), bounds.min.z};
                    bounds.max = {std::max(bounds.max.x, top.x), std::max(bounds.max.y, top.y), bounds.max.z};
                }
                any = true;
            }
        }
    }
    if (!any) return std::nullopt;
    return bounds;
}

}
