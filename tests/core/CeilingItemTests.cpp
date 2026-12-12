#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Items.h>
#include <plynth/core/Plan.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/FalseCeilingCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/ItemCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

const ItemSize kPendant{0.4, 0.4, 0.5};

// The square project with its inside as room r1 (ceiling 3 metres).
Project livingRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A pendant light as the caller would give it, in the middle of the room.
Item newPendant()
{
    Item it;
    it.asset = "pendant";
    it.x = 2.0;
    it.y = 2.0;
    it.size = kPendant;
    return it;
}

// Places an item and returns its id.
Id place(Project& p, Item item)
{
    PlaceItemCommand c("f1", std::move(item));
    test::requireOk(c.apply(p));
    return c.itemId();
}

// The item of the first floor.
Item& itemOf(Project& p, const Id& id)
{
    Item* item = findItem(p.plan.floors[0], id);
    REQUIRE(item != nullptr);
    return *item;
}

// The plan file text as Plynth saves it.
std::string savedText(const nlohmann::ordered_json& json)
{
    return json.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
}

FalseCeiling dropOf(double drop)
{
    FalseCeiling c;
    c.style = "flat";
    c.drop = drop;
    return c;
}

}

TEST_CASE("an item written with no tilt and no ceiling writes none of the plan 14 keys", "[core][plan][json][items14]")
{
    Project p = livingRoom();
    place(p, newPendant());
    const nlohmann::ordered_json json = planToJson(p.plan);
    CHECK(json["version"] == 17);
    const nlohmann::ordered_json& item = json["floors"][0]["items"][0];
    CHECK_FALSE(item.contains("tilt_x"));
    CHECK_FALSE(item.contains("tilt_y"));
    CHECK_FALSE(item.contains("on_ceiling"));
}

TEST_CASE("tilt and the ceiling flag are written when used and read back", "[core][plan][json][items14]")
{
    Project p = livingRoom();
    const Id id = place(p, newPendant());
    Item& item = itemOf(p, id);
    item.tiltX = 12.5;
    item.tiltY = -30.0;
    item.onCeiling = true;
    item.z = 2.5;
    const nlohmann::ordered_json json = planToJson(p.plan);
    const nlohmann::ordered_json& written = json["floors"][0]["items"][0];
    CHECK(written["tilt_x"] == 12.5);
    CHECK(written["tilt_y"] == -30.0);
    CHECK(written["on_ceiling"] == true);
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
}

TEST_CASE("a plan 13 file opens as plan 17 with every item upright and saves with only its version changed and dressing dropped", "[core][plan][json][items14]")
{
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / "plan.v13.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 13);
    std::size_t items = 0;
    for (const Floor& floor : read.plan.floors) {
        for (const Item& item : floor.items) {
            CHECK(item.tiltX == 0.0);
            CHECK(item.tiltY == 0.0);
            CHECK_FALSE(item.onCeiling);
            const ItemMountKind expected = item.wall ? ItemMountKind::Wall : ItemMountKind::None;
            CHECK(itemMountKind(item) == expected);
            ++items;
        }
    }
    CHECK(items > 0);

    const std::string oldVersion = "\"version\": 13,";
    const std::size_t at = text.find(oldVersion);
    REQUIRE(at != std::string::npos);
    std::string expected = text;
    expected.replace(at, oldVersion.size(), "\"version\": 17,");
    CHECK(savedText(planToJson(read.plan)) == test::withoutRoomDressing(expected));
}

TEST_CASE("the plan 14 fixture keeps its tilted and ceiling items and saves with only its version changed", "[core][plan][json][items14]")
{
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / "plan.v14.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 14);
    const Floor& floor = read.plan.floors[0];
    const Item* picture = findItem(floor, "i7rmzy78m");
    const Item* pendant = findItem(floor, "i3pend0ce");
    REQUIRE(picture != nullptr);
    REQUIRE(pendant != nullptr);
    CHECK(picture->tiltX == Approx(20.0));
    CHECK(itemMountKind(*picture) == ItemMountKind::Wall);
    CHECK(pendant->tiltY == Approx(-10.0));
    CHECK(itemMountKind(*pendant) == ItemMountKind::Ceiling);
    CHECK(itemMountName(ItemMountKind::Ceiling) == "ceiling");

    const std::string oldVersion = "\"version\": 14,";
    const std::size_t at = text.find(oldVersion);
    REQUIRE(at != std::string::npos);
    std::string expected = text;
    expected.replace(at, oldVersion.size(), "\"version\": 17,");
    CHECK(savedText(planToJson(read.plan)) == test::withoutRoomDressing(expected));
}

TEST_CASE("a plan is refused for a ceiling item on a wall or a tilt out of range", "[core][plan][json][items14]")
{
    Project p = livingRoom();
    const Id id = place(p, newPendant());
    {
        Plan plan = p.plan;
        plan.floors[0].items[0].tiltX = 181.0;
        CHECK(checkPlan(plan).code == ErrorCode::InvalidValue);
    }
    {
        Plan plan = p.plan;
        plan.floors[0].items[0].onCeiling = true;
        plan.floors[0].items[0].wall = "w1";
        CHECK(checkPlan(plan).code == ErrorCode::InvalidValue);
    }
    {
        nlohmann::ordered_json json = planToJson(p.plan);
        json["floors"][0]["items"][0]["tilt_y"] = "left";
        CHECK_FALSE(planFromJson(json).status.ok());
    }
    CHECK_FALSE(id.empty());
}

TEST_CASE("mounting an item on the ceiling puts its top under the ceiling and taking it off keeps it there", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, newPendant());
    CHECK(itemMountKind(itemOf(p, id)) == ItemMountKind::None);

    SetItemCeilingCommand mount(id, true);
    test::requireOk(mount.apply(p));
    test::requirePlanValid(p.plan);
    CHECK(itemOf(p, id).onCeiling);
    CHECK(itemOf(p, id).z == Approx(2.5));
    CHECK(itemMountKind(itemOf(p, id)) == ItemMountKind::Ceiling);
    CHECK(mount.changes() == Change::Items);
    CHECK(itemProblems(p.plan.floors[0]).empty());

    SetItemCeilingCommand off(id, false);
    test::requireOk(off.apply(p));
    CHECK_FALSE(itemOf(p, id).onCeiling);
    CHECK(itemOf(p, id).z == Approx(2.5));

    off.undo(p);
    CHECK(itemOf(p, id).onCeiling);
    mount.undo(p);
    CHECK_FALSE(itemOf(p, id).onCeiling);
    CHECK(itemOf(p, id).z == Approx(0.0));
}

TEST_CASE("mounting on the ceiling is refused outside a room, for a tall item and for an unknown item", "[core][items][ceiling]")
{
    Project p = livingRoom();
    Item outside = newPendant();
    outside.x = 9.0;
    outside.y = 9.0;
    const Id farAway = place(p, outside);
    SetItemCeilingCommand noRoom(farAway, true);
    CHECK(noRoom.apply(p).code == ErrorCode::InvalidValue);
    CHECK_FALSE(itemOf(p, farAway).onCeiling);

    Item tall = newPendant();
    tall.size = {0.4, 0.4, 3.5};
    const Id tallId = place(p, tall);
    SetItemCeilingCommand tooTall(tallId, true);
    CHECK(tooTall.apply(p).code == ErrorCode::InvalidValue);

    SetItemCeilingCommand unknown("nope", true);
    CHECK(unknown.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("mounting on the ceiling takes an item off its wall and off the item it stood on", "[core][items][ceiling]")
{
    Project p = livingRoom();
    Item lamp = newPendant();
    lamp.wall = "w1";
    lamp.z = 1.0;
    const Id id = place(p, lamp);
    REQUIRE(itemOf(p, id).wall.has_value());
    SetItemCeilingCommand mount(id, true);
    test::requireOk(mount.apply(p));
    CHECK_FALSE(itemOf(p, id).wall.has_value());
    CHECK(itemOf(p, id).onCeiling);
    mount.undo(p);
    CHECK(itemOf(p, id).wall.has_value());

    SetItemWallCommand hang(id, std::string("w2"));
    test::requireOk(mount.apply(p));
    test::requireOk(hang.apply(p));
    CHECK_FALSE(itemOf(p, id).onCeiling);
    CHECK(itemOf(p, id).wall == Id("w2"));
}

TEST_CASE("a ceiling item cannot be placed on a wall and cannot have its height set", "[core][items][ceiling]")
{
    Project p = livingRoom();
    Item bad = newPendant();
    bad.onCeiling = true;
    bad.wall = "w1";
    PlaceItemCommand both("f1", bad);
    CHECK(both.apply(p).code == ErrorCode::InvalidValue);

    Item hung = newPendant();
    hung.onCeiling = true;
    const Id id = place(p, hung);
    CHECK(itemOf(p, id).z == Approx(2.5));
    SetItemHeightCommand height(id, 1.0);
    CHECK(height.apply(p).code == ErrorCode::InvalidValue);
    CHECK(itemOf(p, id).z == Approx(2.5));
}

TEST_CASE("a ceiling item moves to the ceiling of the room it is moved into", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, [] { Item i = newPendant(); i.onCeiling = true; return i; }());
    MoveItemCommand move(id, {1.0, 1.0});
    test::requireOk(move.apply(p));
    CHECK(itemOf(p, id).x == Approx(1.0));
    CHECK(itemOf(p, id).z == Approx(2.5));
}

TEST_CASE("a ceiling item follows the floor's ceiling height and undo puts it back", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, [] { Item i = newPendant(); i.onCeiling = true; return i; }());
    const Id floorItem = place(p, newPendant());
    CHECK(itemOf(p, id).z == Approx(2.5));

    SetCeilingHeightCommand taller("f1", 3.4);
    test::requireOk(taller.apply(p));
    CHECK(itemOf(p, id).z == Approx(2.9));
    CHECK(itemOf(p, floorItem).z == Approx(0.0));
    CHECK((taller.changes() & Change::Items) != 0);
    CHECK(itemProblems(p.plan.floors[0]).empty());

    taller.undo(p);
    CHECK(p.plan.floors[0].ceilingHeight == Approx(3.0));
    CHECK(itemOf(p, id).z == Approx(2.5));
}

TEST_CASE("a ceiling item follows a false ceiling in its room and not one in another room", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, [] { Item i = newPendant(); i.onCeiling = true; return i; }());

    SetFalseCeilingCommand drop("r1", dropOf(0.3));
    test::requireOk(drop.apply(p));
    CHECK(itemOf(p, id).z == Approx(2.2));
    CHECK(itemProblems(p.plan.floors[0]).empty());

    SetFalseCeilingCommand more("r1", dropOf(0.5));
    test::requireOk(more.apply(p));
    CHECK(itemOf(p, id).z == Approx(2.0));

    SetFalseCeilingCommand none("r1", std::nullopt);
    test::requireOk(none.apply(p));
    CHECK(itemOf(p, id).z == Approx(2.5));

    none.undo(p);
    CHECK(itemOf(p, id).z == Approx(2.0));
    more.undo(p);
    CHECK(itemOf(p, id).z == Approx(2.2));
    drop.undo(p);
    CHECK(itemOf(p, id).z == Approx(2.5));
}

TEST_CASE("a ceiling item that no longer touches its ceiling is reported as off_ceiling", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, [] { Item i = newPendant(); i.onCeiling = true; return i; }());
    CHECK(itemProblemName(ItemProblemKind::OffCeiling) == "off_ceiling");
    Floor& floor = p.plan.floors[0];
    CHECK(checkItem(floor, itemOf(p, id)).empty());

    floor.ceilingHeight = 3.5;
    const std::vector<ItemProblem> found = checkItem(floor, itemOf(p, id));
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == ItemProblemKind::OffCeiling);
    CHECK(found[0].item == id);
    CHECK_FALSE(found[0].message.empty());

    std::vector<Item> saved;
    followCeilings(floor, saved);
    CHECK(saved.size() == 1);
    CHECK(itemOf(p, id).z == Approx(3.0));
    CHECK(checkItem(floor, itemOf(p, id)).empty());
    saved.clear();
    followCeilings(floor, saved);
    CHECK(saved.empty());
}

TEST_CASE("swapping the asset of a ceiling item keeps its top on the ceiling", "[core][items][ceiling]")
{
    Project p = livingRoom();
    const Id id = place(p, [] { Item i = newPendant(); i.onCeiling = true; return i; }());
    SwapItemAssetCommand swap(id, "chandelier", ItemSize{0.8, 0.8, 0.9});
    test::requireOk(swap.apply(p));
    CHECK(itemOf(p, id).onCeiling);
    CHECK(itemOf(p, id).z == Approx(2.1));
    swap.undo(p);
    CHECK(itemOf(p, id).z == Approx(2.5));
}

TEST_CASE("tilting an item sets both angles, validates them, merges and undoes", "[core][items][tilt]")
{
    Project p = livingRoom();
    const Id id = place(p, newPendant());
    SetItemTiltCommand first(id, 10.0, 20.0, 7);
    test::requireOk(first.apply(p));
    CHECK(itemOf(p, id).tiltX == Approx(10.0));
    CHECK(itemOf(p, id).tiltY == Approx(20.0));
    CHECK(first.changes() == Change::Items);

    SetItemTiltCommand second(id, 15.0, 25.0, 7);
    test::requireOk(second.apply(p));
    CHECK(first.mergeWith(second));
    SetItemTiltCommand other(id, 1.0, 1.0, 8);
    CHECK_FALSE(first.mergeWith(other));
    first.undo(p);
    CHECK(itemOf(p, id).tiltX == Approx(0.0));
    CHECK(itemOf(p, id).tiltY == Approx(0.0));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    SetItemTiltCommand notANumber(id, nan, 0.0);
    CHECK(notANumber.apply(p).code == ErrorCode::InvalidValue);
    SetItemTiltCommand tooFar(id, 0.0, 200.0);
    CHECK(tooFar.apply(p).code == ErrorCode::InvalidValue);
    SetItemTiltCommand unknown("nope", 1.0, 1.0);
    CHECK(unknown.apply(p).code == ErrorCode::NotFound);
    CHECK(itemOf(p, id).tiltX == Approx(0.0));
}

TEST_CASE("a wall item keeps its tilt when it slides along its wall", "[core][items][tilt]")
{
    Project p = livingRoom();
    Item picture = newPendant();
    picture.asset = "picture";
    picture.size = {0.6, 0.03, 0.45};
    picture.wall = "w1";
    picture.z = 1.2;
    picture.x = 2.0;
    picture.y = 0.1;
    const Id id = place(p, picture);
    SetItemTiltCommand tilt(id, 15.0, 0.0);
    test::requireOk(tilt.apply(p));
    MoveItemOnWallCommand slide(id, 1.5, 1.4);
    test::requireOk(slide.apply(p));
    CHECK(itemOf(p, id).tiltX == Approx(15.0));
    CHECK(itemMountKind(itemOf(p, id)) == ItemMountKind::Wall);
}

TEST_CASE("an upright item places as before and a tilted one keeps its middle where it was", "[core][items][tilt][build]")
{
    Item item;
    item.asset = "lamp";
    item.x = 2.0;
    item.y = 3.0;
    item.z = 1.0;
    item.size = {0.4, 0.4, 1.0};
    const ItemPlacement upright = itemPlacement(item, 0.0);
    CHECK(upright.location.x == Approx(2.0));
    CHECK(upright.location.y == Approx(-3.0));
    CHECK(upright.location.z == Approx(1.0));
    CHECK(upright.rotationX == 0.0);
    CHECK(upright.rotationY == 0.0);

    item.tiltX = 90.0;
    const ItemPlacement forward = itemPlacement(item, 0.0);
    CHECK(forward.rotationX == Approx(1.5707963267948966));
    CHECK(forward.rotationY == Approx(0.0));
    CHECK(forward.location.x == Approx(2.0));
    CHECK(forward.location.y == Approx(-2.5));
    CHECK(forward.location.z == Approx(1.5));

    item.tiltX = 0.0;
    item.tiltY = 30.0;
    const ItemPlacement right = itemPlacement(item, 0.0);
    CHECK(right.rotationX == Approx(0.0));
    CHECK(right.rotationY == Approx(-0.5235987755982988));
}

TEST_CASE("a tilted ceiling item turns about the middle of its top", "[core][items][tilt][build]")
{
    Item item;
    item.asset = "pendant";
    item.x = 1.0;
    item.y = 1.0;
    item.z = 2.0;
    item.size = {0.4, 0.4, 1.0};
    item.onCeiling = true;
    item.tiltX = 90.0;
    const ItemPlacement placed = itemPlacement(item, 0.0);
    CHECK(placed.location.y == Approx(-1.0 + 1.0));
    CHECK(placed.location.z == Approx(3.0));
}

TEST_CASE("a tilted item has a projected outline and an upright one has none", "[core][items][tilt]")
{
    Item item;
    item.asset = "lamp";
    item.x = 2.0;
    item.y = 3.0;
    item.size = {0.4, 0.2, 1.0};
    CHECK(itemTiltedOutline(item).empty());

    item.tiltX = 90.0;
    const std::vector<Vec2> outline = itemTiltedOutline(item);
    REQUIRE(outline.size() >= 3);
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const Vec2& p : outline) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    CHECK(maxX - minX == Approx(0.4));
    CHECK(maxY - minY == Approx(1.0));
    CHECK((minY + maxY) / 2.0 == Approx(3.0));

    item.tiltX = 0.0;
    item.tiltY = 20.0;
    CHECK(itemTiltedOutline(item).size() >= 3);
}
