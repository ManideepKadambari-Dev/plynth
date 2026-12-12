#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/CommandStack.h>
#include <plynth/core/Plan.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <set>
#include <string>

using namespace plynth;

namespace {

// The square project with one of every plan 0.4.0 object on its floor, a surround, a down stair and an open wall.
Project projectWithEverything()
{
    Project p = test::squareProjectWithWalls();
    Floor& f = p.plan.floors[0];
    f.walls[3].kind = WallKind::Open;
    f.walls[3].beam = 0.3;
    Opening o;
    o.id = "o1";
    o.wall = "w1";
    o.offset = 2.0;
    OpeningSurround surround;
    surround.profile = "square";
    surround.side = WallSide::Left;
    surround.material = "plaster";
    o.surround = surround;
    f.openings.push_back(o);
    Stair st;
    st.id = "s1";
    st.x = 1.0;
    st.y = 1.0;
    st.down = true;
    f.stairs.push_back(st);

    Column c;
    c.id = "cl1";
    c.x = 2.0;
    c.y = 2.0;
    c.topWidth = 0.2;
    c.height = 2.5;
    c.base = 0.1;
    c.capital = 0.1;
    c.material = "stone";
    f.columns.push_back(c);
    Pergola pg;
    pg.id = "pg1";
    pg.outline = {{0.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {0.0, 2.0}};
    pg.direction = 90.0;
    pg.slatSpacing = 0.1;
    pg.covering = "slats";
    pg.material = "wood";
    pg.postMaterial = "wood";
    f.pergolas.push_back(pg);
    Awning a;
    a.id = "aw1";
    a.wall = "w1";
    a.start = 0.5;
    a.end = 2.5;
    a.style = "box";
    a.material = "canvas";
    f.awnings.push_back(a);
    FacadeBand b;
    b.id = "bd1";
    b.kind = BandKind::Cornice;
    b.walls = {"w1", "w2"};
    b.height = 2.8;
    f.bands.push_back(b);
    LightWell w;
    w.id = "lw1";
    w.outline = {{5.0, 0.0}, {7.0, 0.0}, {7.0, 1.0}, {5.0, 1.0}};
    w.depth = 2.0;
    w.grating = true;
    f.lightWells.push_back(w);
    FacadeFrame frame;
    frame.id = "fr1";
    frame.wall = "w1";
    frame.start = 0.5;
    frame.end = 2.0;
    frame.fromFloor = f.id;
    frame.toFloor = f.id;
    frame.material = "plaster";
    p.plan.frames.push_back(frame);
    return p;
}

// True when the key appears anywhere in the JSON.
bool hasKey(const Json& j, const std::string& key)
{
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (it.key() == key || hasKey(it.value(), key)) return true;
        }
    } else if (j.is_array()) {
        for (const Json& item : j) {
            if (hasKey(item, key)) return true;
        }
    }
    return false;
}

}

TEST_CASE("plan 0.4.0 objects round trip through the plan file and fit the schema", "[core][plan][json][plan040]")
{
    const Project p = projectWithEverything();
    test::requireOk(checkPlan(p.plan));
    const Json json = planToJson(p.plan);
    CHECK(json["version"] == 17);
    CHECK(json["floors"][0]["walls"][3]["kind"] == "open");
    CHECK(json["floors"][0]["openings"][0].contains("surround"));
    CHECK(json["floors"][0]["stairs"][0]["down"] == true);
    for (const char* key : {"columns", "pergolas", "awnings", "bands", "light_wells"}) CHECK(json["floors"][0].contains(key));
    CHECK(json.contains("frames"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(planToJson(read.plan) == json);
}

TEST_CASE("a plan that uses none of the plan 0.4.0 objects writes none of their keys", "[core][plan][json][plan040]")
{
    const Project p = test::squareProjectWithWalls();
    const Json json = planToJson(p.plan);
    for (const char* key : {"columns", "pergolas", "awnings", "bands", "light_wells", "frames", "surround", "beam", "down"}) {
        INFO(key);
        CHECK_FALSE(hasKey(json, key));
    }
    CHECK_FALSE(json["floors"][0]["walls"][0].contains("kind"));
    CHECK(json["version"] == 17);
}

TEST_CASE("every sample plan reads and writes without a plan 0.4.0 key", "[core][plan][json][plan040]")
{
    const std::filesystem::path dir = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects";
    std::size_t seen = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        const std::filesystem::path file = entry.path() / "plan.json";
        if (!std::filesystem::exists(file)) continue;
        const Json original = Json::parse(test::readTextFile(file));
        const PlanRead read = planFromJson(original);
        INFO(file.string());
        test::requireOk(read.status);
        const Json written = planToJson(read.plan);
        for (const char* key : {"columns", "pergolas", "awnings", "bands", "light_wells", "frames", "surround", "beam", "down"}) {
            INFO(key);
            CHECK(hasKey(written, key) == hasKey(original, key));
        }
        if (read.fileVersion == 10) {
            Json expected = original;
            expected["version"] = kPlanFormatVersion;
            for (Json& floor : expected["floors"])
                if (floor.contains("rooms"))
                    for (Json& room : floor["rooms"]) room.erase("dressing");
            CHECK(written == expected);
        }
        ++seen;
    }
    CHECK(seen >= 3);
}

TEST_CASE("the reader refuses bad plan 0.4.0 values and unknown keys", "[core][plan][json][plan040]")
{
    const Json good = planToJson(projectWithEverything().plan);
    {
        Json j = good;
        j["floors"][0]["walls"][3]["kind"] = "glass";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["bands"][0]["kind"] = "frieze";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["columns"][0]["colour"] = "red";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["openings"][0]["surround"]["side"] = "up";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["awnings"][0]["id"] = "cl1";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
}

TEST_CASE("ids of the new objects are found, taken and new ids avoid them", "[core][plan][plan040]")
{
    Project p = projectWithEverything();
    CHECK(findFloorContaining(p.plan, "cl1") == &p.plan.floors[0]);
    CHECK(findFloorContaining(p.plan, "pg1") == &p.plan.floors[0]);
    CHECK(findFloorContaining(p.plan, "aw1") == &p.plan.floors[0]);
    CHECK(findFloorContaining(p.plan, "bd1") == &p.plan.floors[0]);
    CHECK(findFloorContaining(p.plan, "lw1") == &p.plan.floors[0]);
    CHECK(idInUse(p.plan, "lw1"));
    CHECK(findColumn(p.plan.floors[0], "cl1") != nullptr);
    CHECK(findBand(p.plan.floors[0], "bd1") != nullptr);
    CHECK(findColumn(p.plan.floors[0], "bd1") == nullptr);
    const Id fresh = newId(p.plan, kColumnIdPrefix);
    CHECK(fresh.rfind("cl", 0) == 0);
    CHECK_FALSE(idInUse(p.plan, fresh));
    CHECK(wallKindFromName(wallKindName(WallKind::Open)) == WallKind::Open);
    CHECK(bandKindFromName(bandKindName(BandKind::Cornice)) == BandKind::Cornice);
    CHECK_FALSE(wallKindFromName("glass").has_value());
}

TEST_CASE("deleting the new objects removes them and undo puts them back", "[core][plan][commands][plan040]")
{
    Project p = projectWithEverything();
    const Plan before = p.plan;
    const std::vector<Id> ids = {"cl1", "pg1", "aw1", "bd1", "lw1"};
    DeleteBuild build = makeDeleteCommand(p.plan, ids);
    test::requireOk(build.status);
    CHECK(build.removes.columns == std::vector<Id>{"cl1"});
    CHECK(build.removes.pergolas == std::vector<Id>{"pg1"});
    CHECK(build.removes.awnings == std::vector<Id>{"aw1"});
    CHECK(build.removes.bands == std::vector<Id>{"bd1"});
    CHECK(build.removes.lightWells == std::vector<Id>{"lw1"});
    test::requireOk(build.command->apply(p));
    const Floor& f = p.plan.floors[0];
    CHECK(f.columns.empty());
    CHECK(f.pergolas.empty());
    CHECK(f.awnings.empty());
    CHECK(f.bands.empty());
    CHECK(f.lightWells.empty());
    build.command->undo(p);
    CHECK(p.plan == before);
}

TEST_CASE("an awning goes with its wall when the wall is deleted, a wall with an awning cannot be removed alone", "[core][plan][commands][plan040]")
{
    Project p = projectWithEverything();
    CHECK_FALSE(RemoveWallCommand("w1").apply(p).ok());
    DeleteBuild build = makeDeleteCommand(p.plan, std::vector<Id>{"w1"});
    test::requireOk(build.status);
    CHECK(build.removes.awnings == std::vector<Id>{"aw1"});
    const Plan before = p.plan;
    test::requireOk(build.command->apply(p));
    CHECK(p.plan.floors[0].awnings.empty());
    CHECK(p.plan.floors[0].bands.size() == 1);
    build.command->undo(p);
    CHECK(p.plan == before);
}

TEST_CASE("copying a floor copies the new objects with new ids and maps their walls", "[core][plan][commands][plan040]")
{
    Project p = projectWithEverything();
    CopyFloorCommand copy("f1", 1, {}, false);
    test::requireOk(copy.apply(p));
    REQUIRE(p.plan.floors.size() == 2);
    const Floor& src = p.plan.floors[0];
    const Floor& dst = p.plan.floors[1];
    REQUIRE(dst.columns.size() == 1);
    REQUIRE(dst.pergolas.size() == 1);
    REQUIRE(dst.awnings.size() == 1);
    REQUIRE(dst.bands.size() == 1);
    REQUIRE(dst.lightWells.size() == 1);
    CHECK(dst.columns[0].id != src.columns[0].id);
    CHECK(dst.pergolas[0].id != src.pergolas[0].id);
    CHECK(dst.awnings[0].id != src.awnings[0].id);
    CHECK(dst.bands[0].id != src.bands[0].id);
    CHECK(dst.lightWells[0].id != src.lightWells[0].id);
    CHECK(dst.columns[0].topWidth == src.columns[0].topWidth);
    CHECK(dst.awnings[0].wall != "w1");
    CHECK(findWall(dst, dst.awnings[0].wall) != nullptr);
    REQUIRE(dst.bands[0].walls.size() == 2);
    for (const Id& w : dst.bands[0].walls) CHECK(findWall(dst, w) != nullptr);
    CHECK(dst.walls[3].kind == WallKind::Open);
    CHECK(dst.walls[3].beam == src.walls[3].beam);
    CHECK(dst.openings[0].surround == src.openings[0].surround);
    test::requireOk(checkPlan(p.plan));
}
