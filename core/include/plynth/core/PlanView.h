#pragma once

#include "Geometry.h"
#include "Plan.h"

#include <optional>

namespace plynth {

// How the plan view draws a plan that has no plan image. The view works in pixels, so a plan without an
// image is drawn on a blank sheet at this fixed scale. Nothing of it is written to the project.
inline constexpr double kBlankSheetPixelsPerMetre = 100.0;

// The margin around the building on a blank sheet, in metres, and the smallest sheet the view shows.
inline constexpr double kBlankSheetMargin = 3.0;
inline constexpr double kBlankSheetMinWidth = 12.0;
inline constexpr double kBlankSheetMinHeight = 9.0;

// A box in plan metres.
struct PlanBox {
    double minX = 0.0;
    double minY = 0.0;
    double maxX = 0.0;
    double maxY = 0.0;
};

// Pixels per metre the plan view draws with. The plan's scale when it has one. Without a scale, the fixed
// blank sheet scale when no floor has a plan image. Empty when a plan image waits for its scale to be set.
std::optional<double> viewPixelsPerMetre(const Plan& plan);

// The box around everything on every floor (points, walls as built, items, stairs, lights), or empty when
// there is nothing on any floor.
std::optional<PlanBox> planContentBox(const Plan& plan);

// The blank sheet in plan metres: the content with kBlankSheetMargin around it, at least the smallest sheet
// size and centred on the content. An empty plan gets a default sheet of 20 by 15 metres whose top left is
// 2 metres above and left of the origin.
PlanBox blankSheetBox(const Plan& plan);

}
