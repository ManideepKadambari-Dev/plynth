#include "PlanToolsFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/Facade.h>
#include <plynth/core/InteriorStyles.h>
#include <plynth/core/Library.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/InteriorStyleCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

const std::vector<std::string> kSampleIds{"classic", "industrial", "luxury", "modern_minimal", "plain", "poor", "scandinavian", "shack"};

// The folder of the sample interior styles.
std::filesystem::path samplesFolder()
{
    return std::filesystem::path(PLYNTH_SAMPLES_DIR) / "styles" / "interiors";
}

// The style read from a sample file.
InteriorStyle sample(const std::string& id)
{
    const InteriorStyleParse parsed = readInteriorStyleFile(samplesFolder() / interiorStyleFileName(id));
    INFO(parsed.status.message);
    REQUIRE(parsed.status.ok());
    return parsed.style;
}

// Text without carriage returns, since a checkout may give the sample files Windows line ends.
std::string withoutReturns(std::string text)
{
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

// A project with two rooms on its first floor: r1 (5 by 4, walls w11 to w14, a window o1 and a door o2) and r2 (4 by
// 4 beside it, walls w21 to w24, a window o3).
Project twoRoomProject()
{
    Project p = roomProject();
    Floor& f = p.plan.floors[0];
    addRectangle(f, 2, 6.0, 0.0, 10.0, 4.0, 0.2);
    Room room;
    room.id = "r2";
    room.walls = {"w21", "w22", "w23", "w24"};
    f.rooms.push_back(room);
    addOpeningTo(f, "o1", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    addOpeningTo(f, "o2", "w13", 1.0, OpeningType::Door, 0.9, 2.1, 0.0);
    addOpeningTo(f, "o3", "w21", 2.0, OpeningType::Window, 1.0, 1.2, 0.9);
    return p;
}

// The fixture sets of a room.
std::vector<FixtureSet> setsOf(const Floor& floor, const std::string& room)
{
    std::vector<FixtureSet> out;
    for (const FixtureSet& f : floor.fixtures) {
        if (f.room == room) out.push_back(f);
    }
    return out;
}

// The power a template gives with a light level: the kind's own times the level for a kind that lights, none when the
// kind is not registered.
std::optional<double> expectedPower(const std::string& kind, double level)
{
    const FixtureKind* k = findFixtureKind(kind);
    if (k == nullptr || !k->lights() || k->defaultPower() <= 0.0) return std::nullopt;
    return k->defaultPower() * level;
}

// A small asset for swaps.
PartAsset swapAsset(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {0.3, 0.3, 0.1};
    return a;
}

}

TEST_CASE("assets tagged with a style come first and the interior schema is valid", "[core][interiorstyle][contract433]")
{
    AssetChoice plain;
    plain.id = "chair";
    AssetChoice tagged;
    tagged.id = "gold_chair";
    tagged.tags = {"luxury"};
    const std::vector<AssetChoice> choices{plain, tagged};
    const std::vector<AssetChoice> ordered = assetsForStyle(choices, "luxury");
    REQUIRE(ordered.size() == 2);
    CHECK(ordered[0].id == "gold_chair");
    CHECK(assetsForStyle(choices, "shack") == choices);
    CHECK(assetsForStyle(choices, "") == choices);
    CHECK(interiorStyleFileName("plain") == "plain.interior.json");
    CHECK_FALSE(ApplyInteriorStyleCommand(std::nullopt, "plain").name().empty());

    const nlohmann::json style = nlohmann::json::parse(R"({"format": "plynth-interior", "version": 1, "id": "luxury",
        "name": "Luxury", "materials": {"floor": "oak_planks", "ceiling": "white_paint"},
        "false_ceiling": {"style": "cove", "drop": 0.3}, "fixtures": [{"kind": "downlight", "layout": "grid"}],
        "light_level": 1.0, "window_fill": null, "dressing_tags": ["luxury"]})");
    const std::string problem = test::schemaProblem("interior-style.schema.json", style);
    INFO(problem);
    CHECK(problem.empty());
    nlohmann::json bad = style;
    bad["surprise"] = 1;
    CHECK_FALSE(test::schemaProblem("interior-style.schema.json", bad).empty());
}

TEST_CASE("the sample interior styles pass the schema, read and write back the same text", "[core][interiorstyle]")
{
    for (const std::string& id : kSampleIds) {
        INFO(id);
        const std::filesystem::path file = samplesFolder() / interiorStyleFileName(id);
        const std::string text = withoutReturns(readTextFile(file));
        const std::string problem = schemaProblemForText("interior-style.schema.json", text);
        INFO(problem);
        CHECK(problem.empty());
        const InteriorStyle style = sample(id);
        CHECK(style.id == id);
        CHECK(interiorStyleToJson(style) == text);
        requireOk(checkInteriorStyle(style));
        for (const StyleTrimEntry& e : style.trim) {
            if (e.trim.profile) CHECK(findTrimProfile(*e.trim.profile) != nullptr);
        }
    }
    const InteriorStyleList list = listInteriorStyles(samplesFolder(), {});
    CHECK(list.refused.empty());
    REQUIRE(list.styles.size() == kSampleIds.size());
    for (std::size_t i = 0; i < kSampleIds.size(); ++i) {
        CHECK(list.styles[i].style.id == kSampleIds[i]);
        CHECK(list.styles[i].sample);
    }
    CHECK(sample("shack").windowFill == std::optional<std::string>("boarded"));
    CHECK(sample("plain").windowFill == std::optional<std::string>(""));
    CHECK_FALSE(sample("plain").falseCeiling.has_value());
    REQUIRE(sample("luxury").falseCeiling.has_value());
    CHECK(sample("luxury").falseCeiling->style == "cove");
}

TEST_CASE("the interior samples are found beside the building styles", "[core][interiorstyle]")
{
    const ScopedEnv env("PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR);
    CHECK(sampleInteriorStylesFolder(sampleStylesFolder()) == std::filesystem::path(PLYNTH_SAMPLES_DIR) / "styles" / "interiors");
    CHECK(libraryInteriorStylesFolder("D:/Library") == std::filesystem::path("D:/Library") / "styles" / "interiors");
    const InteriorStyleList samples = sampleInteriorStyles();
    CHECK(samples.styles.size() == kSampleIds.size());
    CHECK(findInteriorStyle(samples, "poor") != nullptr);
    CHECK(findInteriorStyle(samples, "palace") == nullptr);
}

TEST_CASE("an interior style applied to one room changes only that room", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    const Project before = p;
    requireOk(applyInteriorStyle(p, sample("luxury"), Id("r1")));
    requirePlanValid(p.plan);

    const Floor& f = p.plan.floors[0];
    const Room& r1 = *findRoom(f, "r1");
    CHECK(r1.floorMaterial == "grey_tile");
    CHECK(r1.wallMaterial == "painted_wood");
    CHECK(r1.ceilingMaterial == "white_paint");
    CHECK(r1.interiorStyle == "luxury");
    REQUIRE(r1.falseCeiling.has_value());
    CHECK(r1.falseCeiling->style == "cove");
    CHECK_THAT(r1.falseCeiling->drop, WithinAbs(0.3, 1e-9));
    const std::vector<FixtureSet> sets = setsOf(f, "r1");
    REQUIRE(sets.size() == 1);
    CHECK(sets[0].kind == "downlight");
    CHECK(sets[0].layout == "grid");
    CHECK_THAT(sets[0].spacing, WithinAbs(1.2, 1e-9));
    CHECK(sets[0].id.rfind(std::string(kFixtureSetIdPrefix), 0) == 0);
    CHECK(sets[0].power == expectedPower("downlight", 1.2));

    // The other room, the trim, the look, the windows and the plan's own style stay as they were.
    CHECK(*findRoom(f, "r2") == *findRoom(before.plan.floors[0], "r2"));
    CHECK(setsOf(f, "r2").empty());
    CHECK(p.settings == before.settings);
    CHECK_FALSE(p.plan.interiorStyle.has_value());
    CHECK(p.plan.floors[0].openings == before.plan.floors[0].openings);
}

TEST_CASE("an interior style applied to the building styles every room, the trim and the look", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    requireOk(applyInteriorStyle(p, sample("luxury"), std::nullopt));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    for (const Room& r : f.rooms) {
        INFO(r.id);
        CHECK(r.interiorStyle == "luxury");
        CHECK(r.falseCeiling.has_value());
        CHECK(setsOf(f, r.id).size() == 1);
    }
    CHECK(p.plan.interiorStyle == "luxury");
    CHECK(p.settings.trim.skirting.profile == "classic");
    CHECK_THAT(p.settings.trim.skirting.height, WithinAbs(0.16, 1e-9));
    CHECK_THAT(p.settings.trim.cornice.depth, WithinAbs(0.12, 1e-9));
    CHECK(p.settings.trim.sill == TrimSettings{}.sill); // not named by the style
    CHECK_FALSE(p.settings.look.weathering.has_value());
    CHECK_FALSE(p.plan.ruin.has_value());

    // Plain after luxury: the false ceilings and downlights go and the cornice is switched off.
    requireOk(applyInteriorStyle(p, sample("plain"), std::nullopt));
    requirePlanValid(p.plan);
    for (const Room& r : p.plan.floors[0].rooms) {
        INFO(r.id);
        CHECK(r.interiorStyle == "plain");
        CHECK(r.floorMaterial == "oak_planks");
        CHECK_FALSE(r.falseCeiling.has_value());
    }
    CHECK(p.plan.floors[0].fixtures.empty());
    CHECK_FALSE(p.settings.trim.cornice.enabled);
    CHECK(p.plan.interiorStyle == "plain");
}

TEST_CASE("the poor style puts one bulb in the middle of each room and weathers the building", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    requireOk(applyInteriorStyle(p, sample("poor"), std::nullopt));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    const std::vector<FixtureSet> sets = setsOf(f, "r1");
    REQUIRE(sets.size() == 1);
    CHECK(sets[0].layout == "point");
    REQUIRE(sets[0].at.has_value());
    CHECK(sets[0].at->x > 0.1);
    CHECK(sets[0].at->x < 4.9);
    CHECK(sets[0].at->y > 0.1);
    CHECK(sets[0].at->y < 3.9);
    CHECK(sets[0].kind == "bare_bulb");
    CHECK(sets[0].power == expectedPower("bare_bulb", 0.5));
    REQUIRE(p.settings.look.weathering.has_value());
    CHECK_THAT(p.settings.look.weathering->amount, WithinAbs(0.4, 1e-9));
    CHECK_FALSE(p.settings.trim.skirting.enabled);
    CHECK(findRoom(f, "r1")->wallMaterial == "light_render");
}

TEST_CASE("the shack style boards the windows, ruins and weathers the building, and plain takes it off", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    requireOk(applyInteriorStyle(p, sample("shack"), std::nullopt));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    REQUIRE(findOpeningFill("boarded") != nullptr);
    CHECK(findOpening(f, "o1")->fill == std::optional<std::string>("boarded"));
    CHECK(findOpening(f, "o3")->fill == std::optional<std::string>("boarded"));
    CHECK_FALSE(findOpening(f, "o2")->fill.has_value()); // a door keeps its own fill
    REQUIRE(p.plan.ruin.has_value());
    CHECK_THAT(p.plan.ruin->amount, WithinAbs(0.2, 1e-9));
    CHECK_FALSE(p.plan.ruin->roofs);
    CHECK_FALSE(p.plan.ruin->glass);
    CHECK(p.plan.ruin->rubble);
    REQUIRE(p.settings.look.weathering.has_value());
    CHECK_THAT(p.settings.look.weathering->amount, WithinAbs(0.9, 1e-9));
    CHECK(findRoom(f, "r2")->wallMaterial == "timber_cladding");
    CHECK(p.plan.interiorStyle == "shack");
    // The makeshift light is a bare bulb, not the downlight of the finished styles.
    const std::vector<FixtureSet> lights = setsOf(f, "r1");
    REQUIRE(lights.size() == 1);
    CHECK(lights[0].kind == "bare_bulb");

    requireOk(applyInteriorStyle(p, sample("plain"), std::nullopt));
    requirePlanValid(p.plan);
    const Floor& g = p.plan.floors[0];
    CHECK_FALSE(findOpening(g, "o1")->fill.has_value());
    CHECK_FALSE(findOpening(g, "o3")->fill.has_value());
    CHECK_FALSE(p.plan.ruin.has_value());
    CHECK_FALSE(p.settings.look.weathering.has_value());
}

TEST_CASE("a window fill a style names that is not registered leaves the windows alone", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    InteriorStyle style = sample("plain");
    style.windowFill = "no_such_fill";
    requireOk(applyInteriorStyle(p, style, std::nullopt));
    for (const Opening& o : p.plan.floors[0].openings) CHECK_FALSE(o.fill.has_value());
    // A fill the user chose stays when a style takes the style only fills off.
    p.plan.floors[0].openings[0].fill = "fixed_window";
    requireOk(applyInteriorStyle(p, sample("plain"), std::nullopt));
    CHECK(p.plan.floors[0].openings[0].fill == "fixed_window");
}

TEST_CASE("an interior style keeps the assets swapped onto a room's false ceiling and fixtures", "[core][interiorstyle][partasset]")
{
    Project p = twoRoomProject();
    requireOk(applyInteriorStyle(p, sample("luxury"), Id("r1")));
    Floor& f = p.plan.floors[0];
    findRoom(f, "r1")->falseCeiling->asset = swapAsset("plaster_ceiling");
    REQUIRE(f.fixtures.size() == 1);
    f.fixtures[0].asset = swapAsset("brass_downlight");
    requireOk(applyInteriorStyle(p, sample("luxury"), Id("r1")));
    const Floor& g = p.plan.floors[0];
    REQUIRE(findRoom(g, "r1")->falseCeiling.has_value());
    CHECK(findRoom(g, "r1")->falseCeiling->asset == swapAsset("plaster_ceiling"));
    REQUIRE(g.fixtures.size() == 1);
    CHECK(g.fixtures[0].asset == swapAsset("brass_downlight"));
}

TEST_CASE("a refused interior style leaves the project as it was", "[core][interiorstyle]")
{
    Project p = twoRoomProject();
    const Project before = p;
    CHECK(applyInteriorStyle(p, sample("plain"), Id("ghost")).code == ErrorCode::NotFound);

    InteriorStyle badMaterial = sample("plain");
    badMaterial.floorMaterial = "not valid";
    CHECK(applyInteriorStyle(p, badMaterial, std::nullopt).code == ErrorCode::InvalidValue);

    InteriorStyle badProfile = sample("plain");
    badProfile.trim.push_back({TrimKind::Sill, StyleTrim{std::nullopt, std::string("no_such_profile"), std::nullopt, std::nullopt}});
    CHECK(applyInteriorStyle(p, badProfile, std::nullopt).code == ErrorCode::NotFound);

    InteriorStyle badWeathering = sample("poor");
    badWeathering.weathering = 0.01;
    CHECK(applyInteriorStyle(p, badWeathering, std::nullopt).code == ErrorCode::InvalidValue);

    InteriorStyle badLayout = sample("poor");
    badLayout.fixtures[0].layout = "spiral";
    CHECK(applyInteriorStyle(p, badLayout, std::nullopt).code == ErrorCode::InvalidValue);

    InteriorStyle withAsset = sample("luxury");
    withAsset.falseCeiling->asset = swapAsset("x");
    CHECK(applyInteriorStyle(p, withAsset, std::nullopt).code == ErrorCode::InvalidValue);

    CHECK(p == before);
}

TEST_CASE("ApplyInteriorStyleCommand is one undo step that redoes to the same result", "[core][interiorstyle][commands]")
{
    const ScopedEnv env("PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR);
    const std::vector<std::optional<Id>> targets{std::nullopt, Id("r2")};
    for (const std::string& id : kSampleIds) {
        for (const std::optional<Id>& room : targets) {
            INFO(id << (room ? " on r2" : " on the building"));
            Project p = twoRoomProject();
            const Project before = p;
            ApplyInteriorStyleCommand cmd(room, id);
            requireOk(cmd.apply(p));
            const Project after = p;
            CHECK_FALSE(after == before);
            CHECK((cmd.changes() & Change::Rooms) != 0);
            CHECK((cmd.changes() & Change::Lights) != 0);
            CHECK_FALSE(cmd.name().empty());
            cmd.undo(p);
            CHECK(p == before);
            requireOk(cmd.apply(p));
            CHECK(p == after);
        }
    }

    Project p = twoRoomProject();
    const Project before = p;
    ApplyInteriorStyleCommand unknown(std::nullopt, "palace");
    CHECK(unknown.apply(p).code == ErrorCode::NotFound);
    ApplyInteriorStyleCommand noRoom(Id("ghost"), sample("plain"));
    CHECK(noRoom.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);
}

TEST_CASE("an interior style file that breaks the format is refused with where", "[core][interiorstyle]")
{
    const auto parse = [](const std::string& text) { return parseInteriorStyle(text); };
    const std::string head = R"("format":"plynth-interior","version":1,"id":"a","name":"A")";
    CHECK(parse("{").status.code == ErrorCode::BadFile);
    CHECK(parse("[]").status.code == ErrorCode::BadFile);
    CHECK(parse(R"({"format":"plynth-style","version":1,"id":"a","name":"A"})").status.where == "/format");
    CHECK(parse(R"({"format":"plynth-interior","version":3,"id":"a","name":"A"})").status.where == "/version");
    CHECK(parse(R"({"format":"plynth-interior","version":0,"id":"a","name":"A"})").status.where == "/version");
    CHECK(parse("{" + head + R"(,"extra":1})").status.where == "/extra");
    CHECK(parse("{" + head + R"(,"materials":{"roof":"x"}})").status.where == "/materials/roof");
    CHECK(parse("{" + head + R"(,"false_ceiling":{"drop":"low"}})").status.where == "/false_ceiling/drop");
    CHECK(parse("{" + head + R"(,"fixtures":[{"layout":"grid"}]})").status.where == "/fixtures/0/kind");
    CHECK(parse("{" + head + R"(,"trim":{"dado":{}}})").status.where == "/trim/dado");
    CHECK(parse("{" + head + R"(,"window_fill":3})").status.where == "/window_fill");
    CHECK(parse("{" + head + R"(,"dressing_tags":["luxury"]})").status.ok());
    CHECK(parse("{" + head + R"(,"light_level":9})").status.code == ErrorCode::BadFile);
    CHECK(parse(R"({"format":"plynth-interior","version":1,"id":"Bad","name":"A"})").status.code == ErrorCode::BadFile);

    const InteriorStyleParse minimal = parse("{" + head + "}");
    requireOk(minimal.status);
    CHECK_FALSE(minimal.style.windowFill.has_value());
    CHECK(minimal.style.fixtures.empty());
    const InteriorStyleParse defaults = parse("{" + head + R"(,"false_ceiling":{},"fixtures":[{"kind":"sprinkler"}]})");
    requireOk(defaults.status);
    CHECK(defaults.style.falseCeiling == FalseCeiling{});
    REQUIRE(defaults.style.fixtures.size() == 1);
    CHECK(defaults.style.fixtures[0] == InteriorFixtureTemplate{"sprinkler", "grid", 1.2});
}

TEST_CASE("user interior styles are saved, listed and replaced in a folder", "[core][interiorstyle]")
{
    TempDir dir("interiors");
    const auto user = dir.path() / "styles" / "interiors";
    InteriorStyle mine = sample("plain");
    mine.id = "mine";
    mine.name = "Mine";
    requireOk(saveUserInteriorStyle(user, samplesFolder(), mine));
    CHECK(std::filesystem::is_regular_file(user / "mine.interior.json"));
    CHECK(saveUserInteriorStyle(user, samplesFolder(), mine).code == ErrorCode::AlreadyExists);
    mine.floorMaterial = "grey_tile";
    requireOk(saveUserInteriorStyle(user, samplesFolder(), mine, true));
    InteriorStyle taken = mine;
    taken.id = "luxury";
    CHECK(saveUserInteriorStyle(user, samplesFolder(), taken).code == ErrorCode::AlreadyExists);
    InteriorStyle badId = mine;
    badId.id = "Bad Id";
    CHECK(saveUserInteriorStyle(user, samplesFolder(), badId).code == ErrorCode::InvalidValue);

    InteriorStyleList list = listInteriorStyles(samplesFolder(), user);
    REQUIRE(list.styles.size() == kSampleIds.size() + 1);
    CHECK(list.styles.back().style == mine);
    CHECK_FALSE(list.styles.back().sample);

    std::filesystem::copy_file(user / "mine.interior.json", user / "other.interior.json");
    std::ofstream(user / "broken.interior.json") << "{";
    list = listInteriorStyles(samplesFolder(), user);
    CHECK(list.styles.size() == kSampleIds.size() + 1);
    CHECK(list.refused.size() == 2);
    CHECK(listInteriorStyles({}, dir.path() / "nowhere").styles.empty());
}

TEST_CASE("an interior style made from a room or the building gives the same look again", "[core][interiorstyle]")
{
    Project styled = twoRoomProject();
    requireOk(applyInteriorStyle(styled, sample("luxury"), std::nullopt));

    const InteriorStyle fromRoom = interiorStyleFromProject(styled, Id("r1"), "mine", "Mine", "");
    requireOk(checkInteriorStyle(fromRoom));
    CHECK(fromRoom.floorMaterial == "grey_tile");
    CHECK(fromRoom.falseCeiling == sample("luxury").falseCeiling);
    REQUIRE(fromRoom.fixtures.size() == 1);
    CHECK(fromRoom.fixtures[0].kind == "downlight");
    CHECK(fromRoom.trim.empty());
    CHECK_FALSE(fromRoom.weathering.has_value());

    const InteriorStyle fromBuilding = interiorStyleFromProject(styled, std::nullopt, "mine", "Mine", "");
    requireOk(checkInteriorStyle(fromBuilding));
    CHECK(fromBuilding.trim.size() == 5);
    CHECK(fromBuilding.weathering == 0.0);
    CHECK(fromBuilding.ruin == 0.0);
    CHECK(parseInteriorStyle(interiorStyleToJson(fromBuilding)).style == fromBuilding);

    Project again = twoRoomProject();
    requireOk(applyInteriorStyle(again, fromBuilding, std::nullopt));
    CHECK(again.settings.trim == styled.settings.trim);
    for (const Room& r : again.plan.floors[0].rooms) {
        const Room& other = *findRoom(styled.plan.floors[0], r.id);
        CHECK(r.floorMaterial == other.floorMaterial);
        CHECK(r.falseCeiling == other.falseCeiling);
    }
}
