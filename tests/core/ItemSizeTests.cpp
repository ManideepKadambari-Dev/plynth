#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/Items.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/ItemSizeCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <memory>
#include <string>

using namespace plynth;
using Catch::Approx;

namespace {

const ItemSize kSofa{2.0, 0.9, 0.85};

// The square project (4 by 4, ceiling 3 m) with its inside as room r1.
Project house()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// Places an item and returns its id.
Id place(Project& p, Item item)
{
    PlaceItemCommand c("f1", std::move(item));
    test::requireOk(c.apply(p));
    return c.itemId();
}

// An asset item.
Item sofaAt(double x, double y)
{
    Item item;
    item.asset = "sofa";
    item.x = x;
    item.y = y;
    item.size = kSofa;
    return item;
}

// The item with an id on the first floor.
const Item& get(const Project& p, const Id& id)
{
    const Item* item = findItem(p.plan.floors[0], id);
    REQUIRE(item != nullptr);
    return *item;
}

}

TEST_CASE("an item at its library size has no asset size and scales by 1", "[core][item][size]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    const Item& item = get(p, id);
    CHECK_FALSE(item.assetSize.has_value());
    CHECK(itemAssetSize(item) == kSofa);
    CHECK(itemSizeScale(item) == ItemSize{1.0, 1.0, 1.0});
}

TEST_CASE("SetItemSizeCommand gives an item its own size and keeps the library size", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    const Project before = p;

    SetItemSizeCommand c(id, ItemSize{1.0, 0.45, 1.7});
    CHECK(c.name() == "Set item size");
    CHECK(c.changes() == Change::Items);
    test::requireOk(c.apply(p));
    test::requirePlanValid(p.plan);
    const Item& item = get(p, id);
    CHECK(item.size == ItemSize{1.0, 0.45, 1.7});
    REQUIRE(item.assetSize.has_value());
    CHECK(*item.assetSize == kSofa);
    CHECK(itemSizeScale(item).width == Approx(0.5));
    CHECK(itemSizeScale(item).depth == Approx(0.5));
    CHECK(itemSizeScale(item).height == Approx(2.0));
    CHECK(itemFootprint(item).corners[1].x - itemFootprint(item).corners[0].x == Approx(1.0));

    c.undo(p);
    CHECK(p == before);
    test::requireOk(c.apply(p));
    CHECK(get(p, id).size == ItemSize{1.0, 0.45, 1.7});
}

TEST_CASE("a second size keeps the first library size, and the library size again clears it", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    SetItemSizeCommand first(id, ItemSize{1.0, 0.5, 1.0});
    SetItemSizeCommand second(id, ItemSize{3.0, 1.0, 1.0});
    test::requireOk(first.apply(p));
    test::requireOk(second.apply(p));
    CHECK(*get(p, id).assetSize == kSofa);
    CHECK(get(p, id).size == ItemSize{3.0, 1.0, 1.0});

    SetItemSizeCommand same(id, kSofa);
    test::requireOk(same.apply(p));
    CHECK_FALSE(get(p, id).assetSize.has_value());
    CHECK(get(p, id).size == kSofa);
}

TEST_CASE("a reset puts the library size back", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    SetItemSizeCommand c(id, ItemSize{1.0, 0.5, 1.0});
    test::requireOk(c.apply(p));
    const Project sized = p;

    SetItemSizeCommand reset(id, std::nullopt);
    CHECK(reset.name() == "Reset item size");
    test::requireOk(reset.apply(p));
    CHECK(get(p, id).size == kSofa);
    CHECK_FALSE(get(p, id).assetSize.has_value());
    reset.undo(p);
    CHECK(p == sized);

    SetItemSizeCommand again(id, std::nullopt);
    test::requireOk(again.apply(p));
    SetItemSizeCommand nothing(id, std::nullopt);
    test::requireOk(nothing.apply(p));
    CHECK(get(p, id).size == kSofa);
}

TEST_CASE("SetItemSizeCommand refuses what cannot be a size and changes nothing", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    const Project before = p;

    SetItemSizeCommand unknown("i99", ItemSize{1.0, 1.0, 1.0});
    CHECK(unknown.apply(p).code == ErrorCode::NotFound);
    SetItemSizeCommand zero(id, ItemSize{0.0, 1.0, 1.0});
    CHECK(zero.apply(p).code == ErrorCode::InvalidValue);
    SetItemSizeCommand tiny(id, ItemSize{1.0, kItemSizeMin / 2.0, 1.0});
    CHECK(tiny.apply(p).code == ErrorCode::InvalidValue);
    SetItemSizeCommand huge(id, ItemSize{1.0, 1.0, kItemSizeMax * 2.0});
    CHECK(huge.apply(p).code == ErrorCode::InvalidValue);
    SetItemSizeCommand nan(id, ItemSize{1.0, std::nan(""), 1.0});
    CHECK(nan.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);

    Item generated;
    generated.generator = GeneratorUse{};
    generated.generator->name = "bookshelf";
    generated.x = 1.0;
    generated.y = 1.0;
    generated.size = {1.0, 0.3, 2.0};
    p.plan.floors[0].items.push_back(generated);
    p.plan.floors[0].items.back().id = "i50";
    SetItemSizeCommand byValues("i50", ItemSize{2.0, 0.3, 2.0});
    CHECK(byValues.apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("a size set in one drag is one undo step", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    const Project before = p;
    CommandStack stack;
    test::requireOk(stack.push(std::make_unique<SetItemSizeCommand>(id, ItemSize{2.1, 0.9, 0.85}, 7), p));
    test::requireOk(stack.push(std::make_unique<SetItemSizeCommand>(id, ItemSize{2.2, 0.9, 0.85}, 7), p));
    test::requireOk(stack.push(std::make_unique<SetItemSizeCommand>(id, ItemSize{2.3, 0.9, 0.85}, 7), p));
    CHECK(get(p, id).size.width == Approx(2.3));
    stack.undo(p);
    CHECK(p == before);
    stack.redo(p);
    CHECK(get(p, id).size.width == Approx(2.3));
}

TEST_CASE("an item on another item rides up when the lower one grows taller", "[core][item][size][stack]")
{
    Project p = house();
    Item table;
    table.asset = "table";
    table.x = 2.0;
    table.y = 2.0;
    table.size = {1.2, 0.8, 0.75};
    const Id tableId = place(p, table);
    Item lamp;
    lamp.asset = "lamp";
    lamp.x = 2.0;
    lamp.y = 2.0;
    lamp.z = 0.75;
    lamp.on = tableId;
    lamp.size = {0.3, 0.3, 0.5};
    const Id lampId = place(p, lamp);

    SetItemSizeCommand c(tableId, ItemSize{1.2, 0.8, 1.0});
    test::requireOk(c.apply(p));
    test::requirePlanValid(p.plan);
    CHECK(get(p, lampId).z == Approx(1.0));
    c.undo(p);
    CHECK(get(p, lampId).z == Approx(0.75));
}

TEST_CASE("a wall item keeps its centre height and stays flush when resized", "[core][item][size][wall]")
{
    Project p = house();
    Item tv;
    tv.asset = "tv";
    tv.x = 2.0;
    tv.y = 0.3;
    tv.z = 1.0;
    tv.wall = "w1";
    tv.size = {1.2, 0.06, 0.7};
    const Id id = place(p, tv);
    const double centre = itemCentreHeight(get(p, id));

    SetItemSizeCommand c(id, ItemSize{1.8, 0.1, 1.0});
    test::requireOk(c.apply(p));
    test::requirePlanValid(p.plan);
    CHECK(itemCentreHeight(get(p, id)) == Approx(centre));
    const WallItemSpot spot = wallItemSpot(p.plan.floors[0], get(p, id));
    REQUIRE(spot.valid);
    CHECK(spot.gap == Approx(0.0).margin(1e-9));

    SetItemSizeCommand wide(id, ItemSize{5.0, 0.1, 1.0});
    const Project before = p;
    CHECK(wide.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);
}

TEST_CASE("a ceiling item stays under its ceiling when resized", "[core][item][size][ceiling]")
{
    Project p = house();
    Item lamp;
    lamp.asset = "pendant";
    lamp.x = 2.0;
    lamp.y = 2.0;
    lamp.room = "r1";
    lamp.size = {0.4, 0.4, 0.6};
    const Id id = place(p, lamp);
    SetItemCeilingCommand hang(id, true);
    test::requireOk(hang.apply(p));

    SetItemSizeCommand c(id, ItemSize{0.4, 0.4, 1.0});
    test::requireOk(c.apply(p));
    const Item& item = get(p, id);
    CHECK(item.z + item.size.height == Approx(itemCeilingUnderside(p.plan.floors[0], item)));
    SetItemSizeCommand tooTall(id, ItemSize{0.4, 0.4, 5.0});
    CHECK(tooTall.apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("size_changed compares the library with the asset size, not the chosen size", "[core][item][size][problems]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    SetItemSizeCommand c(id, ItemSize{1.0, 0.45, 1.7});
    test::requireOk(c.apply(p));
    const Floor& floor = p.plan.floors[0];

    const AssetLookup same = [](std::string_view) { return std::optional<ItemSize>(ItemSize{2.0, 0.9, 0.85}); };
    bool changed = false;
    for (const ItemProblem& problem : checkItem(floor, get(p, id), same)) changed |= problem.kind == ItemProblemKind::SizeChanged;
    CHECK_FALSE(changed);

    const AssetLookup other = [](std::string_view) { return std::optional<ItemSize>(ItemSize{2.2, 0.9, 0.85}); };
    for (const ItemProblem& problem : checkItem(floor, get(p, id), other)) changed |= problem.kind == ItemProblemKind::SizeChanged;
    CHECK(changed);
}

TEST_CASE("updating the sizes of an asset keeps a size the user chose", "[core][item][size][command]")
{
    Project p = house();
    const Id plain = place(p, sofaAt(1.0, 1.0));
    const Id own = place(p, sofaAt(3.0, 3.0));
    SetItemSizeCommand c(own, ItemSize{1.0, 0.5, 1.0});
    test::requireOk(c.apply(p));

    auto update = updateItemSizesCommand(p, "sofa", ItemSize{2.2, 1.0, 0.85});
    REQUIRE(update != nullptr);
    test::requireOk(update->apply(p));
    CHECK(get(p, plain).size == ItemSize{2.2, 1.0, 0.85});
    CHECK_FALSE(get(p, plain).assetSize.has_value());
    CHECK(get(p, own).size == ItemSize{1.0, 0.5, 1.0});
    CHECK(*get(p, own).assetSize == ItemSize{2.2, 1.0, 0.85});

    CHECK(updateItemSizesCommand(p, "sofa", ItemSize{2.2, 1.0, 0.85}) == nullptr);
}

TEST_CASE("swapping to another asset drops the size of its own", "[core][item][size][command]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    SetItemSizeCommand c(id, ItemSize{1.0, 0.5, 1.0});
    test::requireOk(c.apply(p));
    SwapItemAssetCommand swap(id, "armchair", ItemSize{0.9, 0.9, 0.9});
    test::requireOk(swap.apply(p));
    CHECK(get(p, id).size == ItemSize{0.9, 0.9, 0.9});
    CHECK_FALSE(get(p, id).assetSize.has_value());
    swap.undo(p);
    CHECK(get(p, id).size == ItemSize{1.0, 0.5, 1.0});
    CHECK(*get(p, id).assetSize == kSofa);
}

TEST_CASE("asset_size is written only when set, read back, and checked", "[core][item][size][json]")
{
    Project p = house();
    const Id id = place(p, sofaAt(2.0, 2.0));
    nlohmann::ordered_json json = planToJson(p.plan);
    CHECK_FALSE(json["floors"][0]["items"][0].contains("asset_size"));

    SetItemSizeCommand c(id, ItemSize{1.0, 0.5, 1.0});
    test::requireOk(c.apply(p));
    json = planToJson(p.plan);
    REQUIRE(json["floors"][0]["items"][0].contains("asset_size"));
    CHECK(json["floors"][0]["items"][0]["asset_size"]["width"] == 2.0);
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");

    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK_FALSE(read.migrated);
    CHECK(read.plan == p.plan);

    Plan bad = p.plan;
    bad.floors[0].items[0].assetSize = ItemSize{0.0, 1.0, 1.0};
    CHECK(checkPlan(bad).code == ErrorCode::InvalidValue);
    bad.floors[0].items[0].assetSize.reset();
    bad.floors[0].items[0].generator = GeneratorUse{};
    bad.floors[0].items[0].asset.clear();
    bad.floors[0].items[0].assetSize = kSofa;
    CHECK(checkPlan(bad).code == ErrorCode::InvalidValue);
}

TEST_CASE("the plan 19 fixture keeps an item's own size, and the plan 18 fixture reads at library size",
          "[core][item][size][json]")
{
    const std::filesystem::path folder = PLYNTH_FORMATS_DIR;
    const std::string text = test::readTextFile(folder / "plan.v19.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK_FALSE(read.migrated);
    CHECK(read.fileVersion == 19);
    test::requirePlanValid(read.plan);
    int sized = 0;
    for (const Item& item : read.plan.floors[0].items) {
        if (!item.assetSize) continue;
        ++sized;
        CHECK(item.asset == "sofa");
        CHECK(item.size.width == Approx(4.0));
        CHECK(item.assetSize->width == Approx(2.0));
    }
    CHECK(sized == 1);
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(text)) == "");
    CHECK(test::schemaProblem("plan.v18.schema.json", nlohmann::json::parse(text)) != "");

    const PlanRead old = planFromJson(nlohmann::ordered_json::parse(test::readTextFile(folder / "plan.v18.json")));
    test::requireOk(old.status);
    CHECK(old.migrated);
    for (const Item& item : old.plan.floors[0].items) CHECK_FALSE(item.assetSize.has_value());
}

namespace {

// A library with one lamp, 0.4 m above its pivot is the bulb, and one sofa.
BuildAssetSource library()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/" + std::string(id) + "/asset.blend";
        if (id == "lamp") {
            BuildAssetState state{path, false, "", {}, ItemSize{0.3, 0.3, 0.5}};
            AssetLight light;
            light.type = "spot";
            light.power = 12.0;
            light.offset = {0.1, 0.0, 0.4};
            state.lights = {light};
            return state;
        }
        if (id == "sofa") return BuildAssetState{path, false, "", {}, kSofa};
        return std::nullopt;
    };
}

}

TEST_CASE("the build job scales a resized item's asset and leaves a plain item alone", "[core][item][size][build]")
{
    Project p = house();
    const Id plain = place(p, sofaAt(1.0, 1.0));
    const Id sized = place(p, sofaAt(3.0, 3.0));
    SetItemSizeCommand c(sized, ItemSize{1.0, 0.9, 1.7});
    test::requireOk(c.apply(p));

    const BuildPlan plan = makeBuildPlan(p, library());
    REQUIRE(plan.floors[0].items.size() == 2);
    CHECK(plan.floors[0].items[0].scale.x == 1.0);
    CHECK(plan.floors[0].items[1].scale.x == Approx(0.5));
    CHECK(plan.floors[0].items[1].scale.y == Approx(1.0));
    CHECK(plan.floors[0].items[1].scale.z == Approx(2.0));
    CHECK(plan.floors[0].items[1].size == ItemSize{1.0, 0.9, 1.7});

    test::TempDir tmp("item-size-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& items = job["params"]["floors"][0]["items"];
    REQUIRE(items.size() == 2);
    CHECK_FALSE(items[0].contains("scale"));
    REQUIRE(items[1].contains("scale"));
    CHECK(items[1]["scale"][0].get<double>() == Approx(0.5));
    CHECK(items[1]["scale"][2].get<double>() == Approx(2.0));
    CHECK(items[1]["size"]["height"].get<double>() == Approx(1.7));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    (void)plain;
}

TEST_CASE("a lamp's bulb light follows the scaled size of the lamp", "[core][item][size][build][light]")
{
    Project p = house();
    Item lamp;
    lamp.asset = "lamp";
    lamp.x = 2.0;
    lamp.y = 2.0;
    lamp.size = {0.3, 0.3, 0.5};
    const Id id = place(p, lamp);
    {
        const BuildPlan plan = makeBuildPlan(p, library());
        REQUIRE(plan.spotLights[0].size() == 1);
        CHECK(plan.spotLights[0][0].position.z == Approx(0.4));
        CHECK(plan.spotLights[0][0].position.x == Approx(2.1));
    }
    SetItemSizeCommand c(id, ItemSize{0.6, 0.6, 1.0});
    test::requireOk(c.apply(p));
    const BuildPlan plan = makeBuildPlan(p, library());
    REQUIRE(plan.spotLights[0].size() == 1);
    CHECK(plan.spotLights[0][0].position.z == Approx(0.8));
    CHECK(plan.spotLights[0][0].position.x == Approx(2.2));
}
