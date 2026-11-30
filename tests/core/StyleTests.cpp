#include "PlanToolsFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Library.h>
#include <plynth/core/Styles.h>
#include <plynth/core/commands/StyleCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

// The folder of the sample styles.
std::filesystem::path samplesFolder()
{
    return std::filesystem::path(PLYNTH_SAMPLES_DIR) / "styles";
}

// A project that sets materials on single objects, so applying a style has something to clear: a room with a
// window and a door, a railing, a roof section entry and overrides on walls and the room.
Project houseProject()
{
    Project p = roomProject();
    Floor& f = p.plan.floors[0];
    addOpeningTo(f, "o1", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    addOpeningTo(f, "o2", "w13", 1.0, OpeningType::Door, 0.9, 2.1, 0.0);
    f.walls[0].materialOutside = "stucco";
    f.walls[1].materialInside = "plaster";
    f.rooms[0].floorMaterial = "rug_floor";
    f.rooms[0].wallMaterial = "wallpaper";
    f.rooms[0].ceilingMaterial = "tin_ceiling";
    Railing railing;
    railing.id = "rl1";
    railing.points = {{0.0, 0.0}, {2.0, 0.0}};
    railing.style = "posts_rails";
    railing.material = "own_railing";
    f.railings.push_back(railing);
    RoofSection section;
    section.id = "rf1";
    section.floor = "f1";
    section.x = 2.5;
    section.y = 2.0;
    section.settings.type = "flat";
    section.material = "special_roof";
    p.plan.roofSections.push_back(section);
    return p;
}

// A style that sets one default material.
Style oneMaterial(const std::string& id, Surface surface, const std::string& material)
{
    Style style;
    style.id = id;
    style.name = "Test " + id;
    style.materials.push_back({surface, material});
    return style;
}

// The style read from a sample file.
Style sample(const std::string& id)
{
    const StyleParse parsed = readStyleFile(samplesFolder() / styleFileName(id));
    requireOk(parsed.status);
    return parsed.style;
}

}

TEST_CASE("the sample styles pass the schema and only name things that are registered", "[core][styles]") {
    for (const char* id : {"modern", "cottage", "industrial"}) {
        INFO(id);
        const std::string text = readTextFile(samplesFolder() / styleFileName(id));
        REQUIRE_FALSE(text.empty());
        CHECK(schemaProblemForText("style.schema.json", text).empty());
        const StyleParse parsed = readStyleFile(samplesFolder() / styleFileName(id));
        requireOk(parsed.status);
        CHECK(parsed.style.id == id);
        CHECK_FALSE(parsed.style.description.empty());
        requireOk(checkStyleReferences(parsed.style));
        CHECK(parseStyle(styleToJson(parsed.style)).style == parsed.style);
    }
    const StyleList list = listStyles(samplesFolder(), {});
    CHECK(list.refused.empty());
    REQUIRE(list.styles.size() == 3);
    CHECK(list.styles[0].style.id == "cottage");
    CHECK(list.styles[1].style.id == "industrial");
    CHECK(list.styles[2].style.id == "modern");
    CHECK(list.styles[0].sample);
    CHECK(findStyle(list, "modern") != nullptr);
    CHECK(findStyle(list, "gothic") == nullptr);
}

TEST_CASE("the schema refuses a style with a field it does not know", "[core][styles]") {
    CHECK(schemaProblemForText("style.schema.json", R"({"format":"plynth-style","version":1,"id":"a","name":"A","roof":{"type":"flat","colour":"red"}})") != "");
    CHECK(schemaProblemForText("style.schema.json", R"({"format":"plynth-style","version":1,"id":"A","name":"A"})") != "");
    CHECK(schemaProblemForText("style.schema.json", R"({"format":"plynth-style","version":1,"id":"a","name":"A","trim":{"skirting":{"height":2}}})") != "");
    CHECK(schemaProblemForText("style.schema.json", R"({"format":"plynth-style","version":1,"id":"a","name":"A","materials":{"wall_inside":"white_paint"}})") == "");
}

TEST_CASE("applying a style changes the defaults, trim, roof, railings and windows together", "[core][styles]") {
    Project p = houseProject();
    requireOk(applyStyle(p, sample("modern")));
    requirePlanValid(p.plan);

    const MaterialDefaults& m = p.settings.materials;
    CHECK(m.wallOutside == "light_render");
    CHECK(m.floor == "grey_tile");
    CHECK(m.frame == "brushed_steel");
    CHECK(m.flatRoof == "concrete");
    CHECK(m.door == "painted_wood"); // not named by the style, so unchanged

    CHECK(p.settings.trim.skirting.profile == "square");
    CHECK_THAT(p.settings.trim.skirting.height, WithinAbs(0.08, 1e-9));
    CHECK_FALSE(p.settings.trim.cornice.enabled);
    CHECK(p.settings.trim.cornice.profile == "cove"); // only its switch was named

    CHECK(p.plan.roof.type == "flat");
    CHECK_THAT(p.plan.roof.parapet, WithinAbs(0.3, 1e-9));
    CHECK(p.plan.roofSections[0].settings.type == "flat");

    const Floor& f = p.plan.floors[0];
    CHECK(f.railings[0].style == "glass");
    const Opening& window = *findOpening(f, "o1");
    CHECK(window.trim.frame == true);
    CHECK(window.trim.casing == false);
    CHECK(window.trim.sill == true);
    CHECK(window.trim.casingProfile == "square");
    const Opening& door = *findOpening(f, "o2");
    CHECK_FALSE(door.trim.frame.has_value());
    CHECK_FALSE(door.trim.casing.has_value());

    // Single objects follow the style for the surfaces it sets.
    CHECK_FALSE(f.walls[0].materialOutside.has_value());
    CHECK_FALSE(f.rooms[0].floorMaterial.has_value());
    CHECK_FALSE(f.rooms[0].ceilingMaterial.has_value());
    CHECK_FALSE(f.railings[0].material.has_value());
    CHECK_FALSE(p.plan.roofSections[0].material.has_value());
    // The style sets wall_inside too, so the wall override and the room's wall material go as well.
    CHECK_FALSE(f.walls[1].materialInside.has_value());
    CHECK_FALSE(f.rooms[0].wallMaterial.has_value());
}

TEST_CASE("applying a style without clearing overrides keeps what single objects name", "[core][styles]") {
    Project p = houseProject();
    StyleApplyOptions options;
    options.clearOverrides = false;
    requireOk(applyStyle(p, sample("cottage"), options));
    const Floor& f = p.plan.floors[0];
    CHECK(f.walls[0].materialOutside == "stucco");
    CHECK(f.rooms[0].floorMaterial == "rug_floor");
    CHECK(f.railings[0].material == "own_railing");
    CHECK(p.plan.roofSections[0].material == "special_roof");
    CHECK(p.settings.materials.wallOutside == "red_brick");
    CHECK(p.plan.roof.type == "gable");
    CHECK_THAT(p.plan.roof.pitch, WithinAbs(40.0, 1e-9));
    CHECK(p.plan.roofSections[0].settings.type == "gable");
    CHECK(f.railings[0].style == "spindles");
}

TEST_CASE("every sample style applies to a plain project and keeps the plan valid", "[core][styles]") {
    for (const char* id : {"modern", "cottage", "industrial"}) {
        INFO(id);
        Project p = roomProject();
        requireOk(applyStyle(p, sample(id)));
        requirePlanValid(p.plan);
        requireOk(checkTrimSettings(p.settings.trim));
    }
}

TEST_CASE("a style that is refused leaves the project as it was", "[core][styles]") {
    Project p = houseProject();
    const Project before = p;

    Style unknownRoof = oneMaterial("bad_roof", Surface::Floor, "oak");
    unknownRoof.roof = StyleRoof{"no_such_roof", std::nullopt, std::nullopt, std::nullopt};
    CHECK(applyStyle(p, unknownRoof).code == ErrorCode::NotFound);

    Style unknownRailing = oneMaterial("bad_railing", Surface::Floor, "oak");
    unknownRailing.railingStyle = "no_such_railing";
    CHECK(applyStyle(p, unknownRailing).code == ErrorCode::NotFound);

    Style unknownProfile = oneMaterial("bad_profile", Surface::Floor, "oak");
    unknownProfile.trim.push_back({TrimKind::Skirting, StyleTrim{std::nullopt, std::string("no_such_profile"), std::nullopt, std::nullopt}});
    CHECK(applyStyle(p, unknownProfile).code == ErrorCode::NotFound);

    Style hugeTrim = oneMaterial("huge_trim", Surface::Floor, "oak");
    hugeTrim.trim.push_back({TrimKind::Cornice, StyleTrim{std::nullopt, std::nullopt, 5.0, std::nullopt}});
    CHECK(applyStyle(p, hugeTrim).code == ErrorCode::InvalidValue);

    Style flatPitch = oneMaterial("flat_gable", Surface::Floor, "oak");
    flatPitch.roof = StyleRoof{"gable", 1.0, std::nullopt, std::nullopt};
    CHECK(applyStyle(p, flatPitch).code == ErrorCode::InvalidValue);

    Style badMaterial = oneMaterial("bad_material", Surface::Floor, "not valid");
    CHECK(applyStyle(p, badMaterial).code == ErrorCode::InvalidValue);

    Style empty;
    empty.id = "empty";
    empty.name = "Empty";
    CHECK(applyStyle(p, empty).code == ErrorCode::InvalidValue);

    CHECK(p == before);
}

TEST_CASE("ApplyStyleCommand is one undo step that redoes to the same result", "[core][styles][commands]") {
    Project p = houseProject();
    const Project before = p;
    ApplyStyleCommand cmd(sample("industrial"));
    requireOk(cmd.apply(p));
    const Project after = p;
    CHECK_FALSE(after == before);
    CHECK(cmd.changes() != 0);
    CHECK((cmd.changes() & Change::Settings) != 0);
    CHECK((cmd.changes() & Change::Roofs) != 0);
    CHECK_FALSE(cmd.name().empty());
    cmd.undo(p);
    CHECK(p == before);
    requireOk(cmd.apply(p));
    CHECK(p == after);

    Project untouched = houseProject();
    ApplyStyleCommand refused(oneMaterial("bad", Surface::Floor, "not valid"));
    CHECK(refused.apply(untouched).code == ErrorCode::InvalidValue);
    CHECK(untouched == houseProject());
}

TEST_CASE("a style made from a project reads back and gives the same look", "[core][styles]") {
    Project styled = houseProject();
    requireOk(applyStyle(styled, sample("cottage")));
    const Style saved = styleFromProject(styled, "my_look", "My look", "Made from a project.");
    requireOk(checkStyle(saved));
    CHECK(saved.materials.size() == 20);
    CHECK(saved.trim.size() == 5);
    REQUIRE(saved.roof.has_value());
    CHECK(saved.roof->type == "gable");
    CHECK(saved.railingStyle == "spindles");
    REQUIRE(saved.windows.has_value());
    CHECK(saved.windows->casingProfile == "bevel");

    const StyleParse again = parseStyle(styleToJson(saved));
    requireOk(again.status);
    CHECK(again.style == saved);

    Project other = houseProject();
    requireOk(applyStyle(other, saved));
    CHECK(other.settings.materials == styled.settings.materials);
    CHECK(other.settings.trim == styled.settings.trim);
    CHECK(other.plan.roof == styled.plan.roof);
    CHECK(other.plan.floors[0].railings[0].style == "spindles");
    CHECK(other.plan.floors[0].openings[0].trim == styled.plan.floors[0].openings[0].trim);
}

TEST_CASE("a style file that breaks the format is refused with where", "[core][styles]") {
    const auto bad = [](const std::string& text) { return parseStyle(text); };
    CHECK(bad("not json").status.code == ErrorCode::BadFile);
    CHECK(bad(R"({"format":"other","version":1,"id":"a","name":"A"})").status.where == "/format");
    CHECK(bad(R"({"format":"plynth-style","version":2,"id":"a","name":"A"})").status.where == "/version");
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","extra":1})").status.where == "/extra");
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","materials":{"sky":"x"}})").status.where == "/materials/sky");
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","trim":{"skirting":{"size":1}}})").status.where ==
          "/trim/skirting/size");
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","trim":{"hat":{}}})").status.where == "/trim/hat");
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"A b","name":"A","materials":{"floor":"x"}})").status.code ==
          ErrorCode::BadFile);
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","materials":{"floor":"x y"}})").status.code ==
          ErrorCode::BadFile);
    CHECK(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A"})").status.code == ErrorCode::BadFile); // sets nothing
    requireOk(bad(R"({"format":"plynth-style","version":1,"id":"a","name":"A","materials":{"floor":"x"}})").status);
}

TEST_CASE("user styles are saved, listed, replaced and removed in a folder", "[core][styles]") {
    TempDir dir("styles");
    const auto user = dir.path() / "styles";
    Style mine = oneMaterial("mine", Surface::Floor, "oak_planks");
    requireOk(saveUserStyle(user, samplesFolder(), mine));
    CHECK(std::filesystem::is_regular_file(user / "mine.style.json"));
    CHECK(saveUserStyle(user, samplesFolder(), mine).code == ErrorCode::AlreadyExists);
    mine.materials[0].material = "grey_tile";
    requireOk(saveUserStyle(user, samplesFolder(), mine, true));
    CHECK(saveUserStyle(user, samplesFolder(), oneMaterial("modern", Surface::Floor, "x")).code == ErrorCode::AlreadyExists);
    CHECK(saveUserStyle(user, samplesFolder(), oneMaterial("Bad Id", Surface::Floor, "x")).code == ErrorCode::InvalidValue);

    StyleList list = listStyles(samplesFolder(), user);
    REQUIRE(list.styles.size() == 4);
    CHECK(list.styles[3].style.id == "mine");
    CHECK_FALSE(list.styles[3].sample);
    CHECK(list.styles[3].style.materials[0].material == "grey_tile");

    // A file whose name does not match its id, and a second file with a taken id, are listed as refused.
    std::filesystem::copy_file(user / "mine.style.json", user / "other.style.json");
    std::ofstream(user / "broken.style.json") << "{";
    list = listStyles(samplesFolder(), user);
    CHECK(list.styles.size() == 4);
    CHECK(list.refused.size() == 2);

    CHECK(removeUserStyle(user, samplesFolder(), "modern").code == ErrorCode::InvalidValue);
    CHECK(removeUserStyle(user, samplesFolder(), "ghost").code == ErrorCode::NotFound);
    requireOk(removeUserStyle(user, samplesFolder(), "mine"));
    CHECK_FALSE(std::filesystem::exists(user / "mine.style.json"));
    CHECK(listStyles(samplesFolder(), dir.path() / "nowhere").styles.size() == 3);
}

TEST_CASE("the library styles folder is called styles and the samples folder is found", "[core][styles]") {
    CHECK(libraryStylesFolder("D:/Library").filename() == "styles");
    const ScopedEnv env("PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR);
    CHECK(sampleStylesFolder() == std::filesystem::path(PLYNTH_SAMPLES_DIR) / "styles");
}
