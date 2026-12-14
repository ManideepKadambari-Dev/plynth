#include "PlanToolsFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/Furnish.h>
#include <plynth/core/InteriorStyles.h>
#include <plynth/core/Library.h>
#include <plynth/core/commands/InteriorStyleCommands.h>

#if __has_include(<plynth/core/LightPlan.h>)
#include <plynth/core/LightFixtures.h>
#include <plynth/core/LightPlan.h>
#endif
#if __has_include(<plynth/core/ArchDetails.h>)
#include <plynth/core/ArchDetails.h>
#endif

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

// The style read from a sample file.
InteriorStyle sampleStyle(const std::string& id)
{
    const auto file = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "styles" / "interiors" / interiorStyleFileName(id);
    const InteriorStyleParse parsed = readInteriorStyleFile(file);
    INFO(parsed.status.message);
    REQUIRE(parsed.status.ok());
    return parsed.style;
}

// A project with a bedroom r1 (5 by 4) and a bathroom r2 (4 by 4) beside it on its first floor.
Project bedroomAndBathroom()
{
    Project p = roomProject();
    Floor& f = p.plan.floors[0];
    addRectangle(f, 2, 6.0, 0.0, 10.0, 4.0, 0.2);
    Room room;
    room.id = "r2";
    room.type = "bathroom";
    room.walls = {"w21", "w22", "w23", "w24"};
    f.rooms.push_back(room);
    addOpeningTo(f, "o1", "w13", 1.0, OpeningType::Door, 0.9, 2.1, 0.0);
    return p;
}

// A small style of version 2 with a bedroom entry, made in code.
InteriorStyle roomTypeStyle()
{
    InteriorStyle style;
    style.id = "test_rooms";
    style.name = "Test rooms";
    style.floorMaterial = "oak_planks";
    style.wallMaterial = "white_paint";
    style.light.kelvin = 2700.0;
    style.light.swaps = {{"downlight", "ceiling_light"}};
    style.furniture = {"sofa_a"};
    InteriorRoomStyle bedroom;
    bedroom.roomType = "bedroom";
    bedroom.floorMaterial = "grey_tile";
    bedroom.details.cornice = false;
    bedroom.light.kelvin = 2400.0;
    bedroom.light.swaps = {{"downlight", "pendant"}, {"wall_sconce", "bedside_light"}};
    bedroom.furniture = {"bed_b"};
    style.rooms.push_back(bedroom);
    return style;
}

// The kept entries of a report for one room or light.
std::vector<std::string> keptFor(const InteriorApplyReport& report, const std::string& id)
{
    std::vector<std::string> out;
    for (const InteriorKept& k : report.kept) {
        if (k.id == id) out.push_back(k.what);
    }
    return out;
}

// The items of a floor in a room.
std::vector<Item> itemsIn(const Floor& floor, const std::string& room)
{
    std::vector<Item> out;
    for (const Item& i : floor.items) {
        if (i.room == room) out.push_back(i);
    }
    return out;
}

}

TEST_CASE("an interior style of version 2 writes and reads its light, furniture and room types", "[core][interiorstyle][issue300]")
{
    const InteriorStyle style = roomTypeStyle();
    requireOk(checkInteriorStyle(style));
    const std::string text = interiorStyleToJson(style);
    const nlohmann::json json = nlohmann::json::parse(text);
    CHECK(json.at("version") == 2);
    CHECK(json.at("light").at("kelvin") == 2700.0);
    CHECK(json.at("light").at("swaps").at("downlight") == "ceiling_light");
    CHECK(json.at("furniture") == nlohmann::json::array({"sofa_a"}));
    CHECK(json.at("rooms").at("bedroom").at("materials").at("floor") == "grey_tile");
    CHECK(json.at("rooms").at("bedroom").at("details").at("cornice") == false);
    CHECK_FALSE(json.at("rooms").at("bedroom").at("details").contains("skirting"));
    const std::string problem = test::schemaProblem("interior-style.schema.json", json);
    INFO(problem);
    CHECK(problem.empty());

    const InteriorStyleParse back = parseInteriorStyle(text);
    requireOk(back.status);
    CHECK(back.style == style);
    CHECK(interiorStyleToJson(back.style) == text);
}

TEST_CASE("an interior style file of version 1 still reads and cannot carry the version 2 fields", "[core][interiorstyle][issue300]")
{
    const std::string head = R"("format":"plynth-interior","version":1,"id":"old","name":"Old")";
    const InteriorStyleParse old = parseInteriorStyle("{" + head + R"(,"materials":{"floor":"oak_planks"}})");
    requireOk(old.status);
    CHECK(old.style.floorMaterial == "oak_planks");
    CHECK(old.style.rooms.empty());
    CHECK(parseInteriorStyle("{" + head + R"(,"light":{"kelvin":2700}})").status.where == "/light");
    CHECK(parseInteriorStyle("{" + head + R"(,"rooms":{}})").status.where == "/rooms");
    // Written again it is version 2.
    CHECK(nlohmann::json::parse(interiorStyleToJson(old.style)).at("version") == 2);

    const nlohmann::json v1 = nlohmann::json::parse("{" + head + "}");
    CHECK(test::schemaProblem("interior-style.v1.schema.json", v1).empty());
}

TEST_CASE("a version 2 interior style file that breaks the format is refused with where", "[core][interiorstyle][issue300]")
{
    const auto where = [](const std::string& tail) {
        return parseInteriorStyle(R"({"format":"plynth-interior","version":2,"id":"a","name":"A",)" + tail + "}").status;
    };
    CHECK(where(R"("light":{"kelvin":"warm"})").where == "/light/kelvin");
    CHECK(where(R"("light":{"glow":1})").where == "/light/glow");
    CHECK(where(R"("light":{"swaps":{"downlight":3}})").where == "/light/swaps/downlight");
    CHECK(where(R"("furniture":"sofa")").where == "/furniture");
    CHECK(where(R"("furniture":[1])").where == "/furniture/0");
    CHECK(where(R"("rooms":{"kitchen":{"sofa":1}})").where == "/rooms/kitchen/sofa");
    CHECK(where(R"("rooms":{"kitchen":{"details":{"dado":true}}})").where == "/rooms/kitchen/details/dado");
    CHECK(where(R"("rooms":{"kitchen":{"materials":{"roof":"x"}}})").where == "/rooms/kitchen/materials/roof");
    CHECK(where(R"("light":{"kelvin":500})").code == ErrorCode::BadFile);
    CHECK(where(R"("light":{"swaps":{"downlight":"downlight"}})").code == ErrorCode::BadFile);
    CHECK(where(R"("rooms":{"Kitchen":{}})").code == ErrorCode::BadFile);
    CHECK(where(R"("furniture":["a","a"])").code == ErrorCode::BadFile);
    CHECK(where(R"("rooms":{"kitchen":{"light":{"kelvin":2700}}})").ok());

    InteriorStyle twice = roomTypeStyle();
    twice.rooms.push_back(twice.rooms.front());
    CHECK(checkInteriorStyle(twice).code == ErrorCode::InvalidValue);
    InteriorStyle badMaterial = roomTypeStyle();
    badMaterial.rooms.front().wallMaterial = "not valid";
    CHECK(checkInteriorStyle(badMaterial).code == ErrorCode::InvalidValue);
}

TEST_CASE("a room type's entry is put over the style's own values", "[core][interiorstyle][issue300]")
{
    const InteriorStyle style = roomTypeStyle();
    const InteriorRoomLook bedroom = interiorRoomLook(style, std::string("bedroom"));
    CHECK(bedroom.floorMaterial == "grey_tile");
    CHECK(bedroom.wallMaterial == "white_paint");
    CHECK(bedroom.light.kelvin == 2400.0);
    REQUIRE(bedroom.light.swaps.size() == 2);
    CHECK(bedroom.light.swaps[0] == InteriorLightSwap{"downlight", "pendant"});
    CHECK(bedroom.light.swaps[1] == InteriorLightSwap{"wall_sconce", "bedside_light"});
    CHECK(bedroom.details.cornice == false);
    CHECK(bedroom.furniture == std::vector<std::string>{"bed_b"});

    for (const std::optional<std::string>& other : {std::optional<std::string>("kitchen"), std::optional<std::string>()}) {
        const InteriorRoomLook look = interiorRoomLook(style, other);
        CHECK(look.floorMaterial == "oak_planks");
        CHECK(look.light == style.light);
        CHECK(look.furniture == style.furniture);
        CHECK_FALSE(look.details.cornice.has_value());
    }
}

TEST_CASE("the four new sample styles give each room type its own look", "[core][interiorstyle][issue300]")
{
    for (const std::string& id : {"modern_minimal", "scandinavian", "industrial", "classic"}) {
        INFO(id);
        const InteriorStyle style = sampleStyle(id);
        REQUIRE(style.light.kelvin.has_value());
        const InteriorRoomLook bath = interiorRoomLook(style, std::string("bathroom"));
        CHECK(bath.floorMaterial == "grey_tile");
        CHECK(bath.wallMaterial == "grey_tile");
        CHECK(bath.details.skirting == false);
        CHECK(bath.details.cornice == false);
        CHECK(interiorRoomLook(style, std::string("office")).light.kelvin == 4000.0);
        CHECK(*interiorRoomLook(style, std::string("living")).light.kelvin <= 3000.0);
    }

    Project p = bedroomAndBathroom();
    requireOk(applyInteriorStyle(p, sampleStyle("scandinavian"), std::optional<Id>()));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    CHECK(findRoom(f, "r1")->floorMaterial == "oak_planks");
    CHECK(findRoom(f, "r2")->floorMaterial == "grey_tile");
    CHECK(findRoom(f, "r2")->wallMaterial == "grey_tile");
    CHECK(p.plan.interiorStyle == "scandinavian");
    CHECK(p.settings.trim.skirting.profile == "square");
    CHECK_FALSE(p.settings.trim.cornice.enabled);
}

TEST_CASE("an interior style keeps the values the user set by hand", "[core][interiorstyle][issue300]")
{
    Project p = bedroomAndBathroom();
    findRoom(p.plan.floors[0], "r1")->floorMaterial = "red_brick";
    InteriorApplyReport report;
    InteriorApplyOptions options;
    requireOk(applyInteriorStyle(p, sampleStyle("plain"), options, &report));
    const Floor& f = p.plan.floors[0];
    CHECK(findRoom(f, "r1")->floorMaterial == "red_brick");
    CHECK(findRoom(f, "r1")->wallMaterial == "white_paint");
    CHECK(findRoom(f, "r2")->floorMaterial == "oak_planks");
    CHECK(keptFor(report, "r1") == std::vector<std::string>{"floor_material"});
    CHECK(keptFor(report, "r2").empty());
    CHECK(report.rooms == std::vector<Id>{"r1", "r2"});

    // The user changes the wall of r1 after the style; the next style takes the floor plain gave but not that wall.
    findRoom(p.plan.floors[0], "r1")->wallMaterial = "painted_wood";
    findRoom(p.plan.floors[0], "r1")->floorMaterial = "oak_planks";
    options.earlier = {sampleStyle("plain")};
    requireOk(applyInteriorStyle(p, sampleStyle("modern_minimal"), options, &report));
    const Floor& g = p.plan.floors[0];
    CHECK(findRoom(g, "r1")->floorMaterial == "oak_planks"); // modern minimal gives bedrooms oak, as plain did
    CHECK(findRoom(g, "r1")->wallMaterial == "painted_wood");
    CHECK(findRoom(g, "r1")->interiorStyle == "modern_minimal");
    CHECK(keptFor(report, "r1") == std::vector<std::string>{"wall_material"});
    CHECK(findRoom(g, "r2")->floorMaterial == "grey_tile");

    // Without keeping, the style goes on every value.
    options.keepHandSet = false;
    requireOk(applyInteriorStyle(p, sampleStyle("modern_minimal"), options, &report));
    CHECK(findRoom(p.plan.floors[0], "r1")->wallMaterial == "white_paint");
    CHECK(report.kept.empty());
}

TEST_CASE("a room whose earlier style is not known takes the new style on every value", "[core][interiorstyle][issue300]")
{
    Project p = bedroomAndBathroom();
    Room& r1 = *findRoom(p.plan.floors[0], "r1");
    r1.interiorStyle = "gone_style";
    r1.floorMaterial = "red_brick";
    requireOk(applyInteriorStyle(p, sampleStyle("plain"), Id("r1")));
    CHECK(findRoom(p.plan.floors[0], "r1")->floorMaterial == "oak_planks");
}

TEST_CASE("fixture sets and a false ceiling the user made stay when a style is applied", "[core][interiorstyle][issue300]")
{
    Project p = bedroomAndBathroom();
    Floor& f = p.plan.floors[0];
    FixtureSet mine;
    mine.id = "fx_mine";
    mine.room = "r1";
    mine.kind = "downlight";
    mine.spacing = 0.9;
    f.fixtures.push_back(mine);
    FalseCeiling ceiling;
    ceiling.style = "flat";
    ceiling.drop = 0.2;
    findRoom(f, "r1")->falseCeiling = ceiling;

    InteriorApplyReport report;
    requireOk(applyInteriorStyle(p, sampleStyle("luxury"), InteriorApplyOptions{std::nullopt, Id("r1")}, &report));
    const Floor& g = p.plan.floors[0];
    REQUIRE(g.fixtures.size() == 1);
    CHECK(g.fixtures[0].id == "fx_mine");
    CHECK(findRoom(g, "r1")->falseCeiling == ceiling);
    const std::vector<std::string> kept = keptFor(report, "r1");
    CHECK(std::find(kept.begin(), kept.end(), "fixtures") != kept.end());
    CHECK(std::find(kept.begin(), kept.end(), "false_ceiling") != kept.end());
}

TEST_CASE("an interior style goes on the rooms of one floor only", "[core][interiorstyle][issue300]")
{
    Project p = bedroomAndBathroom();
    const Project before = p;
    const Id floorId = p.plan.floors[0].id;
    InteriorApplyOptions options;
    options.floor = floorId;
    requireOk(applyInteriorStyle(p, sampleStyle("classic"), options));
    for (const Room& r : p.plan.floors[0].rooms) CHECK(r.interiorStyle == "classic");
    CHECK_FALSE(p.plan.interiorStyle.has_value());
    CHECK(p.settings == before.settings);

    Project q = before;
    options.floor = Id("no_such_floor");
    CHECK(applyInteriorStyle(q, sampleStyle("classic"), options).code == ErrorCode::NotFound);
    options.floor = floorId;
    options.room = Id("ghost");
    CHECK(applyInteriorStyle(q, sampleStyle("classic"), options).code == ErrorCode::NotFound);
    CHECK(q == before);

    ApplyInteriorStyleCommand cmd(sampleStyle("classic"), InteriorApplyOptions{floorId});
    CHECK(cmd.name().find("floor") != std::string::npos);
    CHECK((cmd.changes() & Change::Rooms) != 0);
    CHECK((cmd.changes() & Change::Items) == 0);
}

TEST_CASE("furnishing tries the preferred assets first, then the style's, then the fallback", "[core][furnish][issue300]")
{
    Project p = roomProject();
    addOpeningTo(p.plan.floors[0], "o1", "w13", 1.0, OpeningType::Door, 0.9, 2.1, 0.0);
    std::vector<AssetChoice> choices = furnitureChoices();
    AssetChoice tagged = choice("bed_tagged", "bed", 1.4, 1.9, 0.5);
    tagged.tags = {"test_rooms"};
    choices.push_back(tagged);
    const FurnishPreset& preset = *findFurnishPreset("bedroom");
    const auto bedOf = [&](const Floor& floor, const FurnishPreference& preference) {
        const FurnishPlan plan = planFurnishing(floor, floor.rooms[0], preset, choices, 0, preference);
        for (const FurnishedItem& made : plan.items) {
            if (made.slot == "bed") return made.item.asset;
        }
        return std::string();
    };
    const Floor plain = p.plan.floors[0];
    CHECK(bedOf(plain, {}) == "bed_a");
    CHECK(bedOf(plain, FurnishPreference{{}, {"bed_b"}}) == "bed_b");
    CHECK(bedOf(plain, FurnishPreference{{"bed_b"}, {}}) == "bed_b");
    CHECK(bedOf(plain, FurnishPreference{{"no_such_bed"}, {}}) == "bed_a");

    p.plan.floors[0].rooms[0].interiorStyle = "test_rooms";
    const Floor styled = p.plan.floors[0];
    CHECK(bedOf(styled, {}) == "bed_tagged");
    CHECK(bedOf(styled, FurnishPreference{{}, {"bed_b"}}) == "bed_tagged");
    CHECK(bedOf(styled, FurnishPreference{{"bed_b"}, {}}) == "bed_b");

    const FurnishPreference preference = furnishPreferenceFor(interiorRoomLook(roomTypeStyle(), std::string("bedroom")), {"bed", "sofa"});
    CHECK(preference.first == std::vector<std::string>{"bed_b"});
    CHECK(preference.fallback == std::vector<std::string>{"bed", "sofa"});
}

TEST_CASE("an interior style can furnish the empty rooms of its scope in the same undo step", "[core][interiorstyle][furnish][issue300]")
{
    Project p = bedroomAndBathroom();
    addOpeningTo(p.plan.floors[0], "o2", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    const Project before = p;
    InteriorApplyOptions options;
    options.furnish = true;
    options.assets = furnitureChoices();
    options.plynthItems = {"bed_b"};
    ApplyInteriorStyleCommand cmd(roomTypeStyle(), options);
    CHECK((cmd.changes() & Change::Items) != 0);
    requireOk(cmd.apply(p));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    const std::vector<Item> placed = itemsIn(f, "r1");
    REQUIRE_FALSE(placed.empty());
    CHECK(std::any_of(placed.begin(), placed.end(), [](const Item& i) { return i.asset == "bed_b"; }));
    CHECK(itemsIn(f, "r2").empty()); // no furnishing preset suits a bathroom
    CHECK(cmd.report().furnished == std::vector<Id>{"r1"});
    CHECK(cmd.report().itemsPlaced == static_cast<int>(placed.size()));

    const Project after = p;
    cmd.undo(p);
    CHECK(p == before);
    requireOk(cmd.apply(p));
    CHECK(p == after);

    // A room that already has furniture is left as it is.
    Project again = after;
    InteriorApplyReport report;
    requireOk(applyInteriorStyle(again, roomTypeStyle(), options, &report));
    CHECK(report.furnished.empty());
    CHECK(itemsIn(again.plan.floors[0], "r1").size() == placed.size());
}

TEST_CASE("the ids of Plynth's own items come from the samples", "[core][interiorstyle][issue300]")
{
    const ScopedEnv env("PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR);
    const std::vector<std::string> ids = plynthItemIds();
    CHECK(std::find(ids.begin(), ids.end(), "sofa") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "bed") != ids.end());
}

#if __has_include(<plynth/core/LightPlan.h>)

TEST_CASE("an interior style colours and swaps the planned lights and leaves the user's alone", "[core][interiorstyle][lightplan][issue300]")
{
    Project p = bedroomAndBathroom();
    Floor& f = p.plan.floors[0];
    const auto light = [&](const std::string& id, const std::string& fixture, std::optional<double> kelvin, bool planned) {
        LightMarker l;
        l.id = id;
        l.room = "r1";
        l.x = 2.0;
        l.y = 2.0;
        l.z = 2.0;
        l.fixture = fixture;
        l.kind = findLightFixture(fixture)->kind();
        l.kelvin = kelvin;
        l.planned = planned;
        f.lights.push_back(l);
    };
    const double ruleKelvin = lightPlanRuleFor(std::string("bedroom"))->kelvin();
    light("l_main", "downlight", ruleKelvin, true);
    light("l_small", "ceiling_light", ruleKelvin, true);
    light("l_hand", "downlight", 5000.0, true);
    light("l_mine", "downlight", std::nullopt, false);
    const Project before = p;

    InteriorApplyReport report;
    requireOk(applyInteriorStyle(p, sampleStyle("modern_minimal"), InteriorApplyOptions{}, &report));
    requirePlanValid(p.plan);
    const auto find = [&](const std::string& id) {
        for (const LightMarker& l : p.plan.floors[0].lights) {
            if (l.id == id) return l;
        }
        FAIL("no light " << id);
        return LightMarker{};
    };
    CHECK(find("l_main").kelvin == 3000.0);
    CHECK(find("l_main").fixture == "downlight");
    CHECK(find("l_small").fixture == "downlight");
    CHECK(find("l_small").kind == findLightFixture("downlight")->kind());
    CHECK(find("l_hand").kelvin == 5000.0);
    CHECK(find("l_mine") == before.plan.floors[0].lights[3]);
    CHECK(report.lightsChanged == 2);
    CHECK(keptFor(report, "l_hand") == std::vector<std::string>{"light"});

    // Industrial after modern minimal: the modern kelvin is the style's, so it goes; downlights become ceiling lights.
    InteriorApplyOptions options;
    options.earlier = {sampleStyle("modern_minimal")};
    requireOk(applyInteriorStyle(p, sampleStyle("industrial"), options, &report));
    CHECK(find("l_main").kelvin == 2700.0);
    CHECK(find("l_main").fixture == "ceiling_light");
    CHECK(find("l_hand").kelvin == 5000.0);

    // A swap between fixtures that hang differently (a downlight into a pendant) is not made.
    requireOk(applyInteriorStyle(p, roomTypeStyle(), Id("r1")));
    CHECK(find("l_hand").fixture == "downlight");
    CHECK(find("l_main").fixture == "ceiling_light");
}

#endif

#if __has_include(<plynth/core/ArchDetails.h>)

TEST_CASE("an interior style sets skirting and cornices per room type and keeps the user's rules", "[core][interiorstyle][details][issue300]")
{
    Project p = bedroomAndBathroom();
    RoomTypeTrim kitchen;
    kitchen.roomType = "kitchen";
    kitchen.cornice = true;
    p.plan.details.roomTypes.push_back(kitchen);

    requireOk(applyInteriorStyle(p, sampleStyle("classic"), std::optional<Id>()));
    requirePlanValid(p.plan);
    const RoomTypeTrim* bath = findRoomTypeTrim(p.plan.details, "bathroom");
    REQUIRE(bath != nullptr);
    CHECK(bath->skirting == false);
    CHECK(bath->cornice == false);
    REQUIRE(findRoomTypeTrim(p.plan.details, "kitchen") != nullptr);
    CHECK(findRoomTypeTrim(p.plan.details, "kitchen")->cornice == true);

    // Plain after classic takes classic's bathroom rule off again and still keeps the kitchen rule.
    InteriorApplyOptions options;
    options.earlier = {sampleStyle("classic")};
    requireOk(applyInteriorStyle(p, sampleStyle("plain"), options));
    CHECK(findRoomTypeTrim(p.plan.details, "bathroom") == nullptr);
    CHECK(findRoomTypeTrim(p.plan.details, "kitchen") != nullptr);

    // A room or a floor leaves the rules alone.
    Project q = bedroomAndBathroom();
    requireOk(applyInteriorStyle(q, sampleStyle("classic"), Id("r2")));
    CHECK(q.plan.details.roomTypes.empty());
}

#endif
