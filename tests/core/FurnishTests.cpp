#include "PlanToolsFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Furnish.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/commands/FurnishCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

// The floor with the planned items added, each with an id.
Floor withItems(const Floor& floor, const FurnishPlan& plan)
{
    Floor out = floor;
    int n = 0;
    for (const FurnishedItem& made : plan.items) {
        Item item = made.item;
        item.id = "i" + std::to_string(++n);
        out.items.push_back(item);
    }
    return out;
}

// The items of a slot.
std::vector<Item> itemsOf(const FurnishPlan& plan, const std::string& slot)
{
    std::vector<Item> out;
    for (const FurnishedItem& made : plan.items) {
        if (made.slot == slot) out.push_back(made.item);
    }
    return out;
}

// Whether any problem that makes a place unusable was found.
bool hasPlacementProblem(const Floor& floor)
{
    for (const ItemProblem& p : itemProblems(floor)) {
        if (p.kind == ItemProblemKind::NoRoom || p.kind == ItemProblemKind::OutsideRoom ||
            p.kind == ItemProblemKind::OverlapsItem || p.kind == ItemProblemKind::OverlapsWall ||
            p.kind == ItemProblemKind::TooTall) {
            return true;
        }
    }
    return false;
}

// Whether a box has one side on a wall face of the 5 by 4 room (faces at 0.1, 4.9, 0.1 and 3.9).
bool againstAWall(const Item& item)
{
    const auto box = boxOf(item);
    return std::fabs(box[0] - 0.1) < 0.01 || std::fabs(box[2] - 4.9) < 0.01 || std::fabs(box[1] - 0.1) < 0.01 ||
           std::fabs(box[3] - 3.9) < 0.01;
}

// A 5 by 4 room with a door on the bottom wall near the right corner and a window in the middle of the top wall.
Project bedroomWithOpenings()
{
    Project p = roomProject();
    addOpeningTo(p.plan.floors[0], "o1", "w13", 1.0, OpeningType::Door, 0.9, 2.1, 0.0);
    addOpeningTo(p.plan.floors[0], "o2", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    return p;
}

}

TEST_CASE("the four furnishing presets are registered in order", "[core][furnish]") {
    std::vector<std::string> ids;
    for (const FurnishPreset* p : allFurnishPresets()) ids.emplace_back(p->id());
    REQUIRE(ids.size() >= 4);
    CHECK(ids[0] == "bedroom");
    CHECK(ids[1] == "living_room");
    CHECK(ids[2] == "kitchen");
    CHECK(ids[3] == "office");
    CHECK(findFurnishPreset("kitchen") != nullptr);
    CHECK(findFurnishPreset("nothing") == nullptr);
    CHECK(furnishPresetForRoomType("living")->id() == "living_room");
    CHECK(furnishPresetForRoomType("bedroom")->id() == "bedroom");
    CHECK(furnishPresetForRoomType("storage") == nullptr);
    for (const FurnishPreset* p : allFurnishPresets()) {
        INFO(p->id());
        CHECK_FALSE(p->name().empty());
        CHECK_FALSE(p->fillSlots().empty());
    }
}

TEST_CASE("a preset registered later is found and a taken id is refused", "[core][furnish]") {
    class Extra final : public FurnishPreset {
    public:
        std::string_view id() const override { return "extra_test_preset"; }
        std::string_view name() const override { return "Extra"; }
        std::string_view roomType() const override { return "extra_room_type"; }
        int sortKey() const override { return 9999; }
        std::vector<FurnishSlot> fillSlots() const override
        {
            FurnishSlot slot;
            slot.id = "bed";
            slot.categories = {"bed"};
            return {slot};
        }
    };
    CHECK(registerFurnishPreset(std::make_unique<Extra>()));
    CHECK_FALSE(registerFurnishPreset(std::make_unique<Extra>()));
    CHECK(findFurnishPreset("extra_test_preset") != nullptr);
    CHECK(furnishPresetForRoomType("extra_room_type") != nullptr);
}

TEST_CASE("a bedroom gets a bed and a wardrobe that fit and keep clear of the door and window", "[core][furnish]") {
    const Project p = bedroomWithOpenings();
    const Floor& floor = p.plan.floors[0];
    const FurnishPlan plan = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("bedroom"), furnitureChoices());
    requireOk(plan.status);

    const auto beds = itemsOf(plan, "bed");
    const auto wardrobes = itemsOf(plan, "wardrobe");
    REQUIRE(beds.size() == 1);
    REQUIRE(wardrobes.size() == 1);
    CHECK(beds[0].asset == "bed_a");
    CHECK(beds[0].room == "r1");
    CHECK(beds[0].z == 0.0);
    CHECK(beds[0].size.width == 1.6);
    CHECK(againstAWall(beds[0]));
    CHECK(againstAWall(wardrobes[0]));

    const Floor furnished = withItems(floor, plan);
    CHECK_FALSE(hasPlacementProblem(furnished));
    // Nothing stands in the 0.9 m in front of the door (x 3.5 to 4.5 on the bottom wall).
    const std::array<double, 4> doorZone{3.5, 3.0, 4.5, 3.9};
    // A wardrobe is taller than the window sill, so it stays out of the 0.4 m in front of the window.
    const std::array<double, 4> windowZone{1.9, 0.1, 3.1, 0.5};
    for (const FurnishedItem& made : plan.items) {
        INFO(made.slot);
        CHECK_FALSE(boxesOverlap(boxOf(made.item), doorZone));
        if (made.item.size.height > 0.9) {
            CHECK_FALSE(boxesOverlap(boxOf(made.item), windowZone));
        }
    }
}

TEST_CASE("furnishing gives the same result twice and a seed can pick another asset", "[core][furnish]") {
    const Project p = bedroomWithOpenings();
    const Floor& floor = p.plan.floors[0];
    const FurnishPreset& preset = *findFurnishPreset("bedroom");
    const FurnishPlan a = planFurnishing(floor, floor.rooms[0], preset, furnitureChoices());
    const FurnishPlan b = planFurnishing(floor, floor.rooms[0], preset, furnitureChoices());
    CHECK(a.items == b.items);
    CHECK(itemsOf(a, "bed")[0].asset == "bed_a");

    bool sawOther = false;
    for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        const FurnishPlan again = planFurnishing(floor, floor.rooms[0], preset, furnitureChoices(), seed);
        const FurnishPlan twice = planFurnishing(floor, floor.rooms[0], preset, furnitureChoices(), seed);
        CHECK(again.items == twice.items);
        const auto beds = itemsOf(again, "bed");
        REQUIRE(beds.size() == 1);
        sawOther = sawOther || beds[0].asset == "bed_b";
    }
    CHECK(sawOther);
}

TEST_CASE("furnishing reports a missing category and a room that is too small", "[core][furnish]") {
    const Project p = bedroomWithOpenings();
    const Floor& floor = p.plan.floors[0];
    const FurnishPreset& preset = *findFurnishPreset("bedroom");

    std::vector<AssetChoice> noBed = furnitureChoices();
    noBed.erase(std::remove_if(noBed.begin(), noBed.end(), [](const AssetChoice& a) { return a.categories[0] == "bed"; }),
                noBed.end());
    const FurnishPlan missing = planFurnishing(floor, floor.rooms[0], preset, noBed);
    requireOk(missing.status);
    REQUIRE_FALSE(missing.skipped.empty());
    CHECK(missing.skipped[0].slot == "bed");
    CHECK(missing.skipped[0].reason.find("bed") != std::string::npos);
    CHECK_FALSE(itemsOf(missing, "wardrobe").empty());

    const Project tiny = roomProject(2.0, 2.0);
    const FurnishPlan small = planFurnishing(tiny.plan.floors[0], tiny.plan.floors[0].rooms[0], preset, furnitureChoices());
    requireOk(small.status);
    CHECK(itemsOf(small, "bed").empty());
    CHECK(std::any_of(small.skipped.begin(), small.skipped.end(), [](const FurnishSkip& s) { return s.slot == "bed"; }));
}

TEST_CASE("furnishing refuses an unknown room and a room whose walls do not close", "[core][furnish]") {
    Project p = roomProject();
    Floor& floor = p.plan.floors[0];
    Room ghost;
    ghost.id = "r9";
    const FurnishPlan unknown = planFurnishing(floor, ghost, *findFurnishPreset("bedroom"), furnitureChoices());
    CHECK(unknown.status.code == ErrorCode::NotFound);

    floor.walls.pop_back();
    floor.rooms[0].walls.pop_back();
    const FurnishPlan open = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("bedroom"), furnitureChoices());
    CHECK(open.status.code == ErrorCode::InvalidValue);
    CHECK(open.items.empty());
}

TEST_CASE("a living room puts the sofa in front of the television, facing it", "[core][furnish]") {
    const Project p = bedroomWithOpenings();
    const Floor& floor = p.plan.floors[0];
    const FurnishPlan plan = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("living_room"), furnitureChoices());
    requireOk(plan.status);
    const auto tvs = itemsOf(plan, "tv");
    const auto sofas = itemsOf(plan, "sofa");
    REQUIRE(tvs.size() == 1);
    REQUIRE(sofas.size() == 1);
    const Vec2 toTv{tvs[0].x - sofas[0].x, tvs[0].y - sofas[0].y};
    const double length = std::hypot(toTv.x, toTv.y);
    const Vec2 front = itemFront(sofas[0]);
    CHECK((front.x * toTv.x + front.y * toTv.y) / length > 0.95);
    const Vec2 tvFront = itemFront(tvs[0]);
    CHECK((tvFront.x * -toTv.x + tvFront.y * -toTv.y) / length > 0.95);
    CHECK_FALSE(hasPlacementProblem(withItems(floor, plan)));
    CHECK_FALSE(itemsOf(plan, "coffee_table").empty());
}

TEST_CASE("kitchen units stand in a tight row on one wall", "[core][furnish]") {
    const Project p = roomProject(5.0, 4.0);
    const Floor& floor = p.plan.floors[0];
    const FurnishPlan plan = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("kitchen"), furnitureChoices());
    requireOk(plan.status);
    const auto units = itemsOf(plan, "units");
    REQUIRE(units.size() == 3);
    for (std::size_t i = 1; i < units.size(); ++i) {
        const double gap = std::hypot(units[i].x - units[i - 1].x, units[i].y - units[i - 1].y);
        CHECK_THAT(gap, WithinAbs(0.602, 0.01));
        CHECK(units[i].rotation == units[0].rotation);
    }
    CHECK_FALSE(hasPlacementProblem(withItems(floor, plan)));
    CHECK_FALSE(itemsOf(plan, "chairs").empty());
}

TEST_CASE("items already in the room are kept clear of", "[core][furnish]") {
    Project p = bedroomWithOpenings();
    Floor& floor = p.plan.floors[0];
    const FurnishPlan first = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("office"), furnitureChoices());
    requireOk(first.status);
    REQUIRE_FALSE(first.items.empty());
    Item blocker;
    blocker.id = "blocker";
    blocker.asset = "bed_a";
    blocker.room = "r1";
    blocker.x = first.items[0].item.x;
    blocker.y = first.items[0].item.y;
    blocker.rotation = first.items[0].item.rotation;
    blocker.size = {2.0, 1.0, 0.5};
    floor.items.push_back(blocker);
    const FurnishPlan second = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("office"), furnitureChoices());
    requireOk(second.status);
    for (const FurnishedItem& made : second.items) {
        INFO(made.slot);
        CHECK_FALSE(boxesOverlap(boxOf(made.item), boxOf(blocker)));
    }
    // The blocker is a loose box that may well reach into a wall, so only the new items are checked.
    const Floor furnished = withItems(floor, second);
    for (const ItemProblem& problem : itemProblems(furnished)) {
        const bool serious = problem.kind == ItemProblemKind::NoRoom || problem.kind == ItemProblemKind::OutsideRoom ||
                             problem.kind == ItemProblemKind::OverlapsItem || problem.kind == ItemProblemKind::OverlapsWall ||
                             problem.kind == ItemProblemKind::TooTall;
        INFO(problem.message);
        CHECK((!serious || problem.item == "blocker"));
    }
}

TEST_CASE("FurnishRoomCommand places every item as one step that undoes and redoes", "[core][furnish][commands]") {
    Project p = bedroomWithOpenings();
    const Floor& floor = p.plan.floors[0];
    const FurnishPlan plan = planFurnishing(floor, floor.rooms[0], *findFurnishPreset("bedroom"), furnitureChoices());
    requireOk(plan.status);
    std::vector<Item> items;
    for (const FurnishedItem& made : plan.items) items.push_back(made.item);
    REQUIRE(items.size() >= 2);

    const Project before = p;
    FurnishRoomCommand cmd("f1", items);
    CHECK(cmd.itemIds().empty());
    requireOk(cmd.apply(p));
    const Project after = p;
    CHECK(p.plan.floors[0].items.size() == items.size());
    requirePlanValid(p.plan);
    const auto ids = cmd.itemIds();
    CHECK(ids.size() == items.size());
    CHECK(std::set<std::string>(ids.begin(), ids.end()).size() == ids.size());
    CHECK(cmd.changes() == Change::Items);
    CHECK(cmd.floorId() == "f1");
    CHECK_FALSE(cmd.name().empty());
    CHECK(findItem(p.plan.floors[0], ids[0]) != nullptr);

    cmd.undo(p);
    CHECK(p == before);
    requireOk(cmd.apply(p));
    CHECK(p == after);
}

TEST_CASE("FurnishRoomCommand refuses an empty list or an unknown floor and leaves the project as it was", "[core][furnish][commands]") {
    Project p = bedroomWithOpenings();
    const Project before = p;
    FurnishRoomCommand none("f1", {});
    CHECK(none.apply(p).code == ErrorCode::InvalidValue);
    Item item;
    item.asset = "bed_a";
    item.size = {1.0, 1.0, 1.0};
    FurnishRoomCommand lost("f9", {item});
    CHECK(lost.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);

    Item bad = item;
    bad.room = "r9";
    FurnishRoomCommand partial("f1", {item, bad});
    CHECK_FALSE(partial.apply(p).ok());
    CHECK(p == before);
}

TEST_CASE("furnishing takes the assets tagged with the room's interior style first", "[core][furnish][interiorstyle]") {
    Project p = bedroomWithOpenings();
    std::vector<AssetChoice> choices = furnitureChoices();
    AssetChoice worn = choice("bed_worn", "bed", 1.4, 1.9, 0.5);
    worn.tags = {"poor"};
    choices.push_back(worn);
    const FurnishPreset& preset = *findFurnishPreset("bedroom");

    // Without a style the plan is the one of 0.4.2: the first bed by id.
    const Floor plain = p.plan.floors[0];
    CHECK(itemsOf(planFurnishing(plain, plain.rooms[0], preset, choices), "bed")[0].asset == "bed_a");
    CHECK(planFurnishing(plain, plain.rooms[0], preset, choices).items ==
          planFurnishing(plain, plain.rooms[0], preset, furnitureChoices()).items);

    // A poor room takes the worn bed for every seed, and the wardrobe, which has no worn one, as before.
    p.plan.floors[0].rooms[0].interiorStyle = "poor";
    const Floor& poor = p.plan.floors[0];
    for (std::uint32_t seed = 0; seed <= 10; ++seed) {
        INFO("seed " << seed);
        const FurnishPlan plan = planFurnishing(poor, poor.rooms[0], preset, choices, seed);
        requireOk(plan.status);
        const auto beds = itemsOf(plan, "bed");
        REQUIRE(beds.size() == 1);
        CHECK(beds[0].asset == "bed_worn");
        const auto wardrobes = itemsOf(plan, "wardrobe");
        const auto plainWardrobes = itemsOf(planFurnishing(plain, plain.rooms[0], preset, choices, seed), "wardrobe");
        REQUIRE(wardrobes.size() == 1);
        REQUIRE(plainWardrobes.size() == 1);
        CHECK(wardrobes[0].asset == plainWardrobes[0].asset);
    }

    // A style no asset is tagged with furnishes as without a style.
    p.plan.floors[0].rooms[0].interiorStyle = "luxury";
    const Floor& luxury = p.plan.floors[0];
    CHECK(planFurnishing(luxury, luxury.rooms[0], preset, choices).items ==
          planFurnishing(plain, plain.rooms[0], preset, choices).items);
}
