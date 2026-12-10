#include "TestSupport.h"

#include <plynth/core/PlanView.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A plan with one floor and a single 10 by 6 metre wall pair from (0, 0) to (10, 0) and on to (10, 6).
Plan twoWallPlan()
{
    Plan plan = makeEmptyPlan();
    Floor& f = plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 10.0, 0.0, 0.0}, {"p3", 10.0, 6.0, 0.0}};
    Wall a;
    a.id = "w1";
    a.from = "p1";
    a.to = "p2";
    a.thickness = 0.2;
    Wall b = a;
    b.id = "w2";
    b.from = "p2";
    b.to = "p3";
    f.walls = {a, b};
    return plan;
}

}

TEST_CASE("a plan without an image is viewed at the fixed scale", "[planview]")
{
    Plan plan = makeEmptyPlan();
    REQUIRE(viewPixelsPerMetre(plan) == Approx(kBlankSheetPixelsPerMetre));
}

TEST_CASE("the plan scale wins over the fixed scale", "[planview]")
{
    Plan plan = makeEmptyPlan();
    plan.scale.pixelsPerMetre = 42.0;
    REQUIRE(viewPixelsPerMetre(plan) == Approx(42.0));
}

TEST_CASE("a plan image that has no scale yet has no view scale", "[planview]")
{
    Plan plan = makeEmptyPlan();
    plan.floors[0].image = "plan.png";
    REQUIRE_FALSE(viewPixelsPerMetre(plan).has_value());
    plan.scale.pixelsPerMetre = 80.0;
    REQUIRE(viewPixelsPerMetre(plan) == Approx(80.0));
}

TEST_CASE("an empty plan has no content box and gets the default sheet", "[planview]")
{
    const Plan plan = makeEmptyPlan();
    REQUIRE_FALSE(planContentBox(plan).has_value());
    const PlanBox sheet = blankSheetBox(plan);
    REQUIRE(sheet.maxX - sheet.minX == Approx(20.0));
    REQUIRE(sheet.maxY - sheet.minY == Approx(15.0));
}

TEST_CASE("the blank sheet covers the building with a margin", "[planview]")
{
    const Plan plan = twoWallPlan();
    const std::optional<PlanBox> content = planContentBox(plan);
    REQUIRE(content.has_value());
    REQUIRE(content->minX <= 0.0);
    REQUIRE(content->maxX >= 10.0);
    REQUIRE(content->maxY >= 6.0);
    const PlanBox sheet = blankSheetBox(plan);
    REQUIRE(sheet.minX <= content->minX - kBlankSheetMargin + 1e-9);
    REQUIRE(sheet.maxX >= content->maxX + kBlankSheetMargin - 1e-9);
    REQUIRE(sheet.minY <= content->minY - kBlankSheetMargin + 1e-9);
    REQUIRE(sheet.maxY >= content->maxY + kBlankSheetMargin - 1e-9);
}

TEST_CASE("a tiny building still gets the smallest sheet, centred on it", "[planview]")
{
    Plan plan = makeEmptyPlan();
    plan.floors[0].points = {{"p1", 5.0, 5.0, 0.0}};
    const PlanBox sheet = blankSheetBox(plan);
    REQUIRE(sheet.maxX - sheet.minX >= kBlankSheetMinWidth - 1e-9);
    REQUIRE(sheet.maxY - sheet.minY >= kBlankSheetMinHeight - 1e-9);
    REQUIRE((sheet.minX + sheet.maxX) / 2.0 == Approx(5.0));
    REQUIRE((sheet.minY + sheet.maxY) / 2.0 == Approx(5.0));
}

TEST_CASE("the blank sheet covers every floor", "[planview]")
{
    Plan plan = twoWallPlan();
    Floor upper;
    upper.id = "f2";
    upper.name = "Floor 2";
    upper.points = {{"q1", 30.0, 2.0, 0.0}};
    plan.floors.push_back(upper);
    const std::optional<PlanBox> content = planContentBox(plan);
    REQUIRE(content.has_value());
    REQUIRE(content->maxX >= 30.0);
}
