#include "plynth/core/PlanView.h"

#include "plynth/core/Items.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth {

namespace {

// The smallest box around positions, grown as positions are added.
struct Grower {
    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();

    // Takes one more position in, ignoring ones that are not finite.
    void add(Vec2 p)
    {
        if (!std::isfinite(p.x) || !std::isfinite(p.y))
            return;
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
    }

    bool empty() const { return !(minX <= maxX && minY <= maxY); }
};

}

// The scale the plan view draws with.
std::optional<double> viewPixelsPerMetre(const Plan& plan)
{
    if (plan.scale.pixelsPerMetre.has_value())
        return plan.scale.pixelsPerMetre;
    for (const Floor& floor : plan.floors)
        if (floor.image.has_value())
            return std::nullopt;
    return kBlankSheetPixelsPerMetre;
}

// The box around the content of every floor.
std::optional<PlanBox> planContentBox(const Plan& plan)
{
    Grower grow;
    for (const Floor& floor : plan.floors) {
        for (const Point& point : floor.points)
            grow.add(positionOf(point));
        for (const Wall& wall : floor.walls)
            for (const std::vector<Vec2>& ring : wallOutline(floor, wall))
                for (const Vec2& corner : ring)
                    grow.add(corner);
        for (const Item& item : floor.items)
            for (const Vec2& corner : itemFootprint(item).corners)
                grow.add(corner);
        for (const Stair& stair : floor.stairs) {
            grow.add({stair.x, stair.y});
            const StairLayout layout = stairLayout(plan, floor, stair);
            if (layout.status.ok())
                for (const Vec2& corner : layout.footprint)
                    grow.add(corner);
        }
        for (const LightMarker& light : floor.lights)
            grow.add({light.x, light.y});
    }
    if (grow.empty())
        return std::nullopt;
    return PlanBox{grow.minX, grow.minY, grow.maxX, grow.maxY};
}

// The blank sheet around the content.
PlanBox blankSheetBox(const Plan& plan)
{
    const std::optional<PlanBox> content = planContentBox(plan);
    if (!content.has_value())
        return PlanBox{-2.0, -2.0, 18.0, 13.0};
    PlanBox box{content->minX - kBlankSheetMargin, content->minY - kBlankSheetMargin,
                content->maxX + kBlankSheetMargin, content->maxY + kBlankSheetMargin};
    const double centreX = (box.minX + box.maxX) / 2.0;
    const double centreY = (box.minY + box.maxY) / 2.0;
    const double halfWidth = std::max(box.maxX - box.minX, kBlankSheetMinWidth) / 2.0;
    const double halfHeight = std::max(box.maxY - box.minY, kBlankSheetMinHeight) / 2.0;
    return PlanBox{centreX - halfWidth, centreY - halfHeight, centreX + halfWidth, centreY + halfHeight};
}

}
