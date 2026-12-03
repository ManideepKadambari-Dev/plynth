#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Facade.h>
#include <plynth/core/commands/FacadeCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// A window on the wall w2 down to the floor.
Opening shopWindow()
{
    Opening o;
    o.id = "o2";
    o.wall = "w2";
    o.type = OpeningType::Window;
    o.offset = 2.0;
    o.width = 2.4;
    o.sill = 0.0;
    o.height = 2.4;
    return o;
}

}

TEST_CASE("the large door and shop front fills are registered with the types they fit", "[core][fill]")
{
    for (const char* id : {"garage_door", "roller_shutter", "bifold_door", "double_door"}) {
        const OpeningFill* fill = findOpeningFill(id);
        REQUIRE(fill);
        CHECK_FALSE(std::string(fill->name()).empty());
        CHECK(fill->fits(OpeningType::Door));
        CHECK_FALSE(fill->fits(OpeningType::Window));
        CHECK_FALSE(fill->fits(OpeningType::Plain));
        CHECK_FALSE(fill->cornerGlass());
    }
    const OpeningFill* shop = findOpeningFill("shop_front");
    REQUIRE(shop);
    CHECK(shop->fits(OpeningType::Window));
    CHECK_FALSE(shop->fits(OpeningType::Door));
    CHECK_FALSE(shop->cornerGlass());

    const std::vector<const OpeningFill*> all = allOpeningFills();
    CHECK(std::is_sorted(all.begin(), all.end(), [](const OpeningFill* a, const OpeningFill* b) { return a->id() < b->id(); }));
    CHECK(all.size() >= 9);
}

TEST_CASE("an opening is built with a large fill only when it fits its type", "[core][fill]")
{
    Opening door = doorOn("w1", 2.0);
    door.fill = "garage_door";
    CHECK(openingFill(door) == std::optional<std::string>("garage_door"));
    door.fill = "shop_front";
    CHECK_FALSE(openingFill(door));
    Opening window = shopWindow();
    window.fill = "shop_front";
    CHECK(openingFill(window) == std::optional<std::string>("shop_front"));
    window.fill = "roller_shutter";
    CHECK_FALSE(openingFill(window));
    CHECK(checkOpeningFill(std::string("bifold_door"), OpeningType::Door).ok());
    CHECK(checkOpeningFill(std::string("double_door"), OpeningType::Door).ok());
    CHECK(checkOpeningFill(std::string("shop_front"), OpeningType::Window).ok());
    CHECK(checkOpeningFill(std::string("shop_front"), OpeningType::Door).code == ErrorCode::InvalidValue);
}

TEST_CASE("a large fill can be set on an opening with undo and goes into the job", "[commands][fill]")
{
    Project p = squareProjectWithWalls();
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    Opening window = shopWindow();
    p.plan.floors[0].openings = {door, window};
    const Project before = p;

    SetOpeningFillCommand set("o1", std::string("roller_shutter"));
    requireOk(set.apply(p));
    SetOpeningFillCommand shop("o2", std::string("shop_front"));
    requireOk(shop.apply(p));
    requirePlanValid(p.plan);
    CHECK(p.plan.floors[0].openings[0].fill == std::optional<std::string>("roller_shutter"));

    const BuildPlan plan = makeBuildPlan(p, sampleAssetSource(), sampleMaterialSource());
    CHECK(std::none_of(plan.problems.begin(), plan.problems.end(), [](const BuildProblem& b) { return b.code == "fill_unknown"; }));
    TempDir tmp("large-fills");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& openings = job["params"]["floors"][0]["openings"];
    CHECK(openings[0]["fill"] == "roller_shutter");
    CHECK(openings[1]["fill"] == "shop_front");
    CHECK(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());

    shop.undo(p);
    set.undo(p);
    CHECK(p == before);
}

TEST_CASE("a large fill on the wrong type is reported and the opening gets its own fill", "[core][fill]")
{
    Project p = squareProjectWithWalls();
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    door.fill = "shop_front";
    p.plan.floors[0].openings = {door};
    const BuildPlan plan = makeBuildPlan(p, sampleAssetSource(), sampleMaterialSource());
    CHECK(std::any_of(plan.problems.begin(), plan.problems.end(),
                      [](const BuildProblem& b) { return b.code == "fill_unknown" && b.object == "o1"; }));
    CHECK_FALSE(plan.floors[0].openings[0].fill);
}
