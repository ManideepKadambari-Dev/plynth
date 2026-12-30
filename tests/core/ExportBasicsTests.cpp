#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/Exporter.h>
#include <plynth/core/Trim.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square with room r1, a sofa and a ceiling light.
Project litSquare()
{
    Project p = plynth::test::squareProjectWithWalls();
    p.settings.name = "Square";
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    Item sofa;
    sofa.id = "i1";
    sofa.asset = "sofa";
    sofa.room = "r1";
    sofa.x = 2.0;
    sofa.y = 3.0;
    sofa.size = {1.8, 0.9, 0.8};
    p.plan.floors[0].items = {sofa};
    LightMarker light;
    light.id = "l1";
    light.room = "r1";
    light.x = 2.0;
    light.y = 2.0;
    light.z = 2.9;
    p.plan.floors[0].lights = {light};
    return p;
}

// Says whether a group holds a member.
bool holds(const ExportGroup& group, const std::string& kind, const std::string& id)
{
    return std::any_of(group.members.begin(), group.members.end(),
                       [&](const ExportMember& m) { return m.kind == kind && m.id == id; });
}

// The automatic group with an id.
const ExportGroup* groupOf(const std::vector<ExportGroup>& groups, const std::string& id)
{
    for (const ExportGroup& g : groups) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

}

TEST_CASE("exportFileStem makes a safe file name", "[core][export]") {
    REQUIRE(exportFileStem("My Flat 2") == "My_Flat_2");
    REQUIRE(exportFileStem("  ") == "Building");
    REQUIRE(exportFileStem("") == "Building");
    REQUIRE(exportFileStem("a/b\\c:d") == "a_b_c_d");
    REQUIRE(exportFileStem("  Flat   -  one!! ") == "Flat_-_one");
    REQUIRE(exportFileStem("Flat_-ok") == "Flat_-ok");
    REQUIRE(exportFileStem("Wohnung \xC3\xBC") == "Wohnung");
    REQUIRE(exportFileStem(std::string(100, 'a')) == std::string(64, 'a'));
    REQUIRE(exportFileStem(std::string(63, 'a') + " b") == std::string(63, 'a'));
}

TEST_CASE("the single and grouped exporters are registered", "[core][export]") {
    const Exporter* single = findExporter("single");
    REQUIRE(single);
    REQUIRE(single->id() == kSingleExporterId);
    REQUIRE_FALSE(single->description().empty());
    REQUIRE(findExporter("grouped"));
    REQUIRE(findExporter("grouped")->id() == kGroupedExporterId);

    Project project = makeNewProject();
    project.settings.name = "My Flat 2";
    std::vector<ExportGroup> groups;
    plynth::test::requireOk(single->groups(project, groups));
    REQUIRE(groups.size() == 1);
    REQUIRE(groups[0].id == "building");
    REQUIRE(groups[0].file == "My_Flat_2.glb");
    REQUIRE(groups[0].members.empty());

    bool found = false;
    for (const Exporter* e : allExporters()) found = found || e->id() == "single";
    REQUIRE(found);
}

TEST_CASE("an exporter with a taken or badly formed id is dropped", "[core][export]") {
    class Odd final : public Exporter {
    public:
        explicit Odd(std::string id) : id_(std::move(id)) {}
        std::string_view id() const override { return id_; }
        std::string_view name() const override { return "Odd"; }
        std::string_view description() const override { return "Odd."; }
        Status groups(const Project&, std::vector<ExportGroup>&) const override { return {}; }

    private:
        std::string id_;
    };
    REQUIRE_FALSE(registerExporter(std::make_unique<Odd>("single")));
    REQUIRE_FALSE(registerExporter(std::make_unique<Odd>("Upper")));
    REQUIRE_FALSE(registerExporter(std::make_unique<Odd>("")));
    REQUIRE_FALSE(registerExporter(nullptr));
}

TEST_CASE("export profile names round trip", "[core][export][profile]") {
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        REQUIRE(exportProfileFromName(exportProfileName(profile)) == profile);
    }
    REQUIRE(exportProfileName(ExportProfile::Plain) == "plain");
    REQUIRE(exportProfileName(ExportProfile::Unreal) == "unreal");
    REQUIRE_FALSE(exportProfileFromName("Unreal"));
    REQUIRE_FALSE(exportProfileFromName(""));
    REQUIRE(ExportSettings{}.profile == ExportProfile::Plain);
}

TEST_CASE("quality status and phase names round trip", "[core][export]") {
    for (const QualityStatus s : {QualityStatus::Pass, QualityStatus::Warning, QualityStatus::Fail, QualityStatus::Skipped}) {
        REQUIRE(qualityStatusFromName(qualityStatusName(s)) == s);
    }
    REQUIRE(qualityStatusName(QualityStatus::Fail) == "fail");
    REQUIRE_FALSE(qualityStatusFromName("maybe"));
    REQUIRE(qualityPhaseFromName("scene") == QualityPhase::Scene);
    REQUIRE(qualityPhaseFromName("file") == QualityPhase::File);
    REQUIRE(qualityPhaseName(QualityPhase::File) == "file");
    REQUIRE_FALSE(qualityPhaseFromName("later"));
}

TEST_CASE("expectedWallBounds of the square room", "[core][export]") {
    const std::optional<ExportBounds> bounds = expectedWallBounds(plynth::test::squareProjectWithWalls());
    REQUIRE(bounds);
    REQUIRE(bounds->min.x == Approx(-0.1));
    REQUIRE(bounds->min.y == Approx(-4.1));
    REQUIRE(bounds->min.z == Approx(0.0));
    REQUIRE(bounds->max.x == Approx(4.1));
    REQUIRE(bounds->max.y == Approx(0.1));
    REQUIRE(bounds->max.z == Approx(3.0));
    REQUIRE_FALSE(expectedWallBounds(makeNewProject()));
}

TEST_CASE("expectedWallBounds follows the floor elevation", "[core][export]") {
    Project project = plynth::test::squareProjectWithWalls();
    Floor upper = plynth::test::squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    project.plan.floors.push_back(upper);
    const std::optional<ExportBounds> bounds = expectedWallBounds(project);
    REQUIRE(bounds);
    REQUIRE(bounds->min.z == Approx(0.0));
    REQUIRE(bounds->max.z > 3.0);
}

TEST_CASE("rounded corners shorten the bounds of a turned wall and not of a straight one", "[core][export]") {
    const std::optional<ExportBounds> square = expectedWallBounds(plynth::test::squareProjectWithWalls(), 0.05);
    REQUIRE(square);
    CHECK(square->min.x == Approx(-0.1));
    CHECK(square->min.y == Approx(-4.1));
    CHECK(square->max.x == Approx(4.1));
    CHECK(square->max.y == Approx(0.1));

    // A wall at 45 degrees ends in a corner that points along x and y.
    Project turned = makeNewProject();
    Floor& floor = turned.plan.floors[0];
    floor.points = {{"p1", 1.0, -1.0, 0.0}, {"p2", 2.0, -2.0, 0.0}};
    Wall wall;
    wall.id = "w1";
    wall.from = "p1";
    wall.to = "p2";
    wall.thickness = 0.2;
    floor.walls = {wall};
    const std::optional<ExportBounds> sharp = expectedWallBounds(turned);
    const std::optional<ExportBounds> rounded = expectedWallBounds(turned, 0.01);
    REQUIRE(sharp);
    REQUIRE(rounded);
    CHECK(sharp->min.x == Approx(0.8586).margin(1e-4));
    CHECK(sharp->max.y == Approx(-0.8586).margin(1e-4));
    const double back = 0.01 * std::sqrt(0.5);
    CHECK(rounded->min.x == Approx(sharp->min.x + back));
    CHECK(rounded->min.y == Approx(sharp->min.y + back));
    CHECK(rounded->max.x == Approx(sharp->max.x - back));
    CHECK(rounded->max.y == Approx(sharp->max.y - back));
    CHECK(rounded->min.z == sharp->min.z);
    CHECK(rounded->max.z == sharp->max.z);

    CHECK(wallRoundingWidth(turned) == Approx(0.01));
    turned.settings.look.bevel = 0.03;
    CHECK(wallRoundingWidth(turned) == Approx(0.03));
    turned.settings.look.bevel = 0.004;
    CHECK(wallRoundingWidth(turned) == Approx(0.004));
}

TEST_CASE("trim, railings and guards have their export groups", "[core][exportgroups][finish]")
{
    Project p = litSquare();
    p.settings.exportMode = ExportMode::Grouped;
    std::vector<ExportGroup> groups = automaticExportGroups(p);
    const ExportGroup* structure = groupOf(groups, "structure");
    const ExportGroup* surfaces = groupOf(groups, "surfaces");
    const ExportGroup* furniture = groupOf(groups, "furniture_r1");
    REQUIRE(structure != nullptr);
    REQUIRE(surfaces != nullptr);
    REQUIRE(furniture != nullptr);
    CHECK(holds(*structure, "trim", "f1"));
    CHECK(holds(*surfaces, "railing", ""));
    CHECK(holds(*surfaces, "guard", ""));
    CHECK(holds(*surfaces, "light", ""));
    CHECK_FALSE(holds(*furniture, "dressing", "r1"));

    for (TrimKind kind : {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill}) {
        trimStyle(p.settings.trim, kind).enabled = false;
    }
    groups = automaticExportGroups(p);
    CHECK_FALSE(holds(*groupOf(groups, "structure"), "trim", "f1"));
}
