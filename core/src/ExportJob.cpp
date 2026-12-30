#include "plynth/core/ExportJob.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/Plan.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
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

namespace {

// A unit step from one corner toward another. Zero when they are the same point.
Vec2 stepToward(Vec2 from, Vec2 to)
{
    const double x = to.x - from.x;
    const double y = to.y - from.y;
    const double size = std::hypot(x, y);
    return size > 1e-9 ? Vec2{x / size, y / size} : Vec2{0.0, 0.0};
}

// Adds a corner of a wall to the bounds, pulled back to where a rounding of this width starts on the side that keeps
// the most of it.
void addCorner(ExportBounds& bounds, Vec2 before, Vec2 at, Vec2 after, double width)
{
    const Vec2 a = stepToward(at, before);
    const Vec2 b = stepToward(at, after);
    const auto back = [width](double first, double second) { return width * std::max(0.0, std::min(first, second)); };
    bounds.min.x = std::min(bounds.min.x, at.x + back(a.x, b.x));
    bounds.min.y = std::min(bounds.min.y, at.y + back(a.y, b.y));
    bounds.max.x = std::max(bounds.max.x, at.x - back(-a.x, -b.x));
    bounds.max.y = std::max(bounds.max.y, at.y - back(-a.y, -b.y));
}

}

// The widest rounding of the walls: the build's own width, or the project's when that is wider.
double wallRoundingWidth(const Project& project)
{
    return std::max(kBuildBevelWidth, project.settings.look.bevel.value_or(0.0));
}

// The world bounds of every wall of the project.
std::optional<ExportBounds> expectedWallBounds(const Project& project, double rounding)
{
    const std::vector<double> levels = floorElevations(project.plan);
    constexpr double inf = std::numeric_limits<double>::infinity();
    ExportBounds bounds{{inf, inf, inf}, {-inf, -inf, -inf}};
    bool any = false;
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        for (const WallSolid& solid : wallSolids(project.plan.floors[i])) {
            const double low = levels[i] + solid.bottom;
            const double high = levels[i] + solid.height;
            const std::vector<Vec2>& points = solid.outline.points;
            const std::vector<Vec2>& slope = solid.outline.slope;
            const std::size_t count = points.size();
            const auto topOf = [&](std::size_t k) {
                if (k >= slope.size()) return points[k];
                return Vec2{points[k].x + slope[k].x * solid.height, points[k].y + slope[k].y * solid.height};
            };
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t before = (k + count - 1) % count;
                const std::size_t after = (k + 1) % count;
                // The rounding of a leaning corner is measured square to it, which reaches further along the ground.
                const double lean = k < slope.size() ? std::hypot(slope[k].x, slope[k].y) : 0.0;
                const double width = rounding * std::sqrt(1.0 + lean * lean);
                addCorner(bounds, points[before], points[k], points[after], width);
                if (k < slope.size()) addCorner(bounds, topOf(before), topOf(k), topOf(after), width);
                bounds.min.z = std::min(bounds.min.z, low);
                bounds.max.z = std::max(bounds.max.z, high);
                any = true;
            }
        }
    }
    if (!any) return std::nullopt;
    return bounds;
}

}
