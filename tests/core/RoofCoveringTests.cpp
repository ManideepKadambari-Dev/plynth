#include "RoofShapeChecks.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/RoofCoverings.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/RoundTowers.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/RoofCommands.h>
#include <plynth/core/commands/RoofCoveringCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using namespace plynth::test::roofshape;
using Catch::Approx;

namespace {

const std::vector<double> kOneLevel{0.0};

// A thatch covering with the given thickness and rounding.
RoofCovering thatch(double thickness = 0.35, double rounding = 0.15)
{
    RoofCovering covering;
    covering.type = "thatch";
    covering.thickness = thickness;
    covering.rounding = rounding;
    return covering;
}

// A project of one 6 by 4 m room with a roof of the type on the default, thatched when thatched is true.
Project cottage(const std::string& type, bool thatched, double overhang = 0.4, double pitch = 40.0)
{
    Project project = makeNewProject();
    project.plan = rectanglePlan();
    project.plan.roof.type = type;
    project.plan.roof.pitch = pitch;
    project.plan.roof.overhang = overhang;
    if (thatched) project.plan.roof.covering = thatch();
    return project;
}

// A project of one round room of 24 walls, radius 4 m, with a cone roof, thatched when thatched is true.
Project roundHut(bool thatched)
{
    Project project = makeNewProject();
    std::vector<Vec2> points;
    for (int k = 0; k < 24; ++k) {
        const double a = 2.0 * std::numbers::pi * k / 24.0;
        points.push_back({5.0 + 4.0 * std::cos(a), 5.0 + 4.0 * std::sin(a)});
    }
    addOutlineRoom(project.plan.floors[0], points);
    project.plan.roof.type = "cone";
    project.plan.roof.pitch = 45.0;
    project.plan.roof.overhang = 0.5;
    if (thatched) project.plan.roof.covering = thatch();
    return project;
}

// A project of one round tower of curved walls, radius 3 m and 0.3 m thick round (4, 4), with a thatched cone of
// pitch 45 and overhang 0.3, as the round hut of the 0.4.3 pictures.
Project thatchedTower(int arcs)
{
    Project project = makeNewProject();
    RoundTower tower;
    tower.centre = {4.0, 4.0};
    tower.radius = 3.0;
    tower.thickness = 0.3;
    tower.arcs = arcs;
    tower.fromFloor = project.plan.floors.front().id;
    tower.toFloor = project.plan.floors.front().id;
    AddRoundTowerCommand add(tower);
    REQUIRE(add.apply(project).ok());
    project.plan.roof.type = "cone";
    project.plan.roof.pitch = 45.0;
    project.plan.roof.overhang = 0.3;
    project.plan.roof.covering = thatch(0.4, 0.15);
    return project;
}

// The roof covering part maker.
const PartMaker& coveringMaker()
{
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "roof_coverings") return *maker;
    }
    FAIL("the roof_coverings maker is not registered");
    return *allPartMakers().front();
}

// What the covering maker gives for the project's first floor.
PartOutput coveringParts(const Project& project)
{
    const std::vector<double> levels = floorElevations(project.plan);
    PartInput input;
    input.project = &project;
    input.floor = &project.plan.floors[0];
    input.floorIndex = 0;
    input.levels = &levels;
    return coveringMaker().floorParts(input);
}

// The number of parts of a kind.
std::size_t partsOfKind(const std::vector<BuildPart>& parts, const std::string& kind)
{
    return static_cast<std::size_t>(
        std::count_if(parts.begin(), parts.end(), [&](const BuildPart& p) { return p.kind == kind; }));
}

// The highest point of a part's faces and sweeps.
double topOfPart(const BuildPart& part)
{
    double top = -1e18;
    for (const PartFace& face : part.faces) {
        for (const Vec3& p : face.outline) top = std::max(top, p.z);
    }
    for (const PartSweep& sweep : part.sweeps) {
        for (const auto& section : sweep.sweep.sections) {
            for (const Vec3& p : section) top = std::max(top, p.z);
        }
    }
    return top;
}

// Checks every sweep of a part has at least two sections of the same count of at least three distinct points.
void checkSweeps(const BuildPart& part)
{
    for (const PartSweep& sweep : part.sweeps) {
        REQUIRE(sweep.sweep.sections.size() >= 2);
        const std::size_t count = sweep.sweep.sections.front().size();
        CHECK(count >= 3);
        for (const auto& section : sweep.sweep.sections) {
            REQUIRE(section.size() == count);
            for (std::size_t i = 0; i < section.size(); ++i) {
                const Vec3 a = section[i];
                const Vec3 b = section[(i + 1) % section.size()];
                CHECK(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) > 1e-6);
                CHECK(std::isfinite(a.x));
                CHECK(std::isfinite(a.z));
            }
        }
        CHECK_FALSE(sweep.slot.empty());
    }
}

}

TEST_CASE("a section without a covering keeps its faces", "[core][thatch][contract433]")
{
    RoofFace face;
    face.outline = {{0.0, 0.0, 3.0}, {1.0, 0.0, 3.0}, {1.0, 1.0, 3.0}};
    const std::vector<RoofFace> faces{face};
    CHECK(applyRoofCovering(RoofInput{}, faces) == faces);
    CHECK(checkRoofCoveringValues(RoofCovering{}, "").ok());
    CHECK(findRoofCoveringType("no_such_covering") == nullptr);
}

TEST_CASE("thatch is a registered roof covering", "[core][thatch]")
{
    const RoofCoveringType* type = findRoofCoveringType("thatch");
    REQUIRE(type != nullptr);
    CHECK(type->name() == "Thatch");
    const std::vector<const RoofCoveringType*> all = allRoofCoveringTypes();
    CHECK(std::find(all.begin(), all.end(), type) != all.end());
    CHECK(checkRoofCoveringChoice(thatch()).ok());
    const std::vector<std::string> kinds = coveringMaker().kinds();
    CHECK(std::find(kinds.begin(), kinds.end(), "roof_thatch") != kinds.end());
    CHECK(coveringMaker().order() == 51);
    CHECK(coveringMaker().exportGroup() == "surfaces");
}

TEST_CASE("the values of a roof covering are checked", "[core][thatch]")
{
    CHECK(checkRoofCoveringValues(thatch(), "/roof/covering").ok());
    CHECK(checkRoofCoveringValues(thatch(0.05, 0.0), "").ok());
    CHECK(checkRoofCoveringValues(thatch(1.0, 1.0), "").ok());

    const Status thin = checkRoofCoveringValues(thatch(0.01, 0.0), "/roof/covering");
    CHECK_FALSE(thin.ok());
    CHECK(thin.where == "/roof/covering/thickness");
    CHECK_FALSE(checkRoofCoveringValues(thatch(1.5, 0.1), "").ok());
    CHECK_FALSE(checkRoofCoveringValues(thatch(std::nan(""), 0.1), "").ok());
    const Status round = checkRoofCoveringValues(thatch(0.2, 0.3), "/roof/covering");
    CHECK_FALSE(round.ok());
    CHECK(round.where == "/roof/covering/rounding");
    CHECK_FALSE(checkRoofCoveringValues(thatch(0.3, -0.1), "").ok());

    RoofCovering named = thatch();
    named.type = "Not A Name";
    CHECK_FALSE(checkRoofCoveringValues(named, "").ok());
    named.type = "reed_bundles";
    CHECK(checkRoofCoveringValues(named, "").ok());
    CHECK_FALSE(checkRoofCoveringChoice(named).ok());
    CHECK(checkRoofCoveringChoice(named).message.find("thatch") != std::string::npos);

    RoofCovering material = thatch();
    material.material = "bad name!";
    CHECK_FALSE(checkRoofCoveringValues(material, "").ok());
    material.material = "straw";
    CHECK(checkRoofCoveringValues(material, "").ok());
}

TEST_CASE("thatch takes the place of the covering and fascia and keeps the underside", "[core][thatch]")
{
    for (const std::string type : {"gable", "hip", "dutch_gable", "flat", "cone", "dome"}) {
        INFO(type);
        const Project plain = cottage(type, false);
        const Project thatched = cottage(type, true);
        const FloorRoofs before = floorRoofs(plain.plan, 0, kOneLevel);
        const FloorRoofs after = floorRoofs(thatched.plan, 0, kOneLevel);
        REQUIRE(before.roofs.size() == 1);
        REQUIRE(after.roofs.size() == 1);
        CHECK(before.roofs[0].covering.empty());
        CHECK(after.roofs[0].covering == "thatch");
        CHECK(after.roofs[0].type == before.roofs[0].type);
        CHECK_FALSE(facesOf(before.roofs, RoofPart::Covering).empty());
        CHECK(facesOf(after.roofs, RoofPart::Covering).empty());
        CHECK(facesOf(after.roofs, RoofPart::Edge).empty());
        CHECK(facesOf(after.roofs, RoofPart::Underside) == facesOf(before.roofs, RoofPart::Underside));
        CHECK(facesOf(after.roofs, RoofPart::Gable) == facesOf(before.roofs, RoofPart::Gable));
        checkHulls(thatched.plan, 0, after.roofs);
    }
}

TEST_CASE("a thatched gable cottage gets one thatch part with a rounded front and a ridge roll", "[core][thatch]")
{
    const Project project = cottage("gable", true);
    const PartOutput out = coveringParts(project);
    CHECK(out.problems.empty());
    REQUIRE(out.parts.size() == 1);
    const BuildPart& part = out.parts[0];
    CHECK(part.kind == "roof_thatch");
    CHECK(part.id == "roof");
    CHECK(part.object == project.plan.floors[0].id + "_Roof_00_Thatch");
    CHECK_FALSE(part.bevel);
    CHECK(part.faces.size() == 2);
    CHECK(part.hulls.size() == part.faces.size());
    for (const PartFace& face : part.faces) {
        CHECK(face.slot.rfind("Thatch", 0) == 0);
        CHECK(face.outline.size() >= 3);
    }

    std::size_t closed = 0;
    std::size_t open = 0;
    for (const PartSweep& sweep : part.sweeps) {
        CHECK(sweep.slot.rfind("Thatch", 0) == 0);
        if (sweep.sweep.closed) {
            ++closed;
            CHECK(sweep.sweep.sections.size() >= 6);
        } else {
            ++open;
            CHECK(sweep.sweep.sections.size() == 2);
        }
    }
    CHECK(closed == 1);
    CHECK(open == 1);
    checkSweeps(part);

    // The thatch stands at least its thickness over the ridge, and the roll rises above that.
    const FloorRoofs plain = floorRoofs(cottage("gable", false).plan, 0, kOneLevel);
    const double ridge = topOf(facesOf(plain.roofs, RoofPart::Covering));
    double topFaces = -1e18;
    for (const PartFace& face : part.faces) {
        for (const Vec3& p : face.outline) topFaces = std::max(topFaces, p.z);
    }
    CHECK(topFaces >= ridge + 0.35 - 1e-9);
    CHECK(topOfPart(part) > topFaces);
}

TEST_CASE("each top face of the thatch lies its thickness above its covering face", "[core][thatch]")
{
    for (const std::string type : {"gable", "hip", "cone"}) {
        INFO(type);
        const Project project = cottage(type, true, 0.3, 35.0);
        const PartOutput out = coveringParts(project);
        REQUIRE(out.parts.size() == 1);
        const FloorRoofs plain = floorRoofs(cottage(type, false, 0.3, 35.0).plan, 0, kOneLevel);
        const std::vector<RoofFace> covering = facesOf(plain.roofs, RoofPart::Covering);
        REQUIRE(out.parts[0].faces.size() == covering.size());
        for (std::size_t i = 0; i < covering.size(); ++i) {
            const Vec3 n = newellOf(covering[i].outline);
            const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            const Vec3 u{n.x / len, n.y / len, n.z / len};
            const Vec3 o = covering[i].outline.front();
            for (const Vec3& p : out.parts[0].faces[i].outline) {
                const double above = (p.x - o.x) * u.x + (p.y - o.y) * u.y + (p.z - o.z) * u.z;
                CHECK(above == Approx(0.35).margin(1e-4));
            }
        }
        checkSweeps(out.parts[0]);
    }
}

TEST_CASE("a thatched cone on a round hut gets one closed rounded front", "[core][thatch][cone]")
{
    const Project project = roundHut(true);
    const FloorRoofs roofs = floorRoofs(project.plan, 0, kOneLevel);
    REQUIRE(roofs.roofs.size() == 1);
    CHECK(roofs.roofs[0].type == "cone");
    const PartOutput out = coveringParts(project);
    REQUIRE(out.parts.size() == 1);
    const BuildPart& part = out.parts[0];
    CHECK(part.faces.size() == 24);
    REQUIRE(part.sweeps.size() == 1);
    CHECK(part.sweeps[0].sweep.closed);
    CHECK(part.sweeps[0].sweep.sections.size() == 24);
    checkSweeps(part);
}

TEST_CASE("plans without a covering give no covering parts and the same build", "[core][thatch]")
{
    const Project plain = cottage("gable", false);
    CHECK_FALSE(coveringMaker().listedFor(plain));
    const PartOutput out = coveringParts(plain);
    CHECK(out.parts.empty());
    CHECK(out.problems.empty());
    const BuildPlan plan = makeBuildPlan(plain, BuildAssetSource{});
    for (const std::vector<BuildPart>& parts : plan.floorParts) CHECK(partsOfKind(parts, "roof_thatch") == 0);

    CHECK(coveringMaker().listedFor(cottage("gable", true)));
    Project onSection = plain;
    const std::vector<RoofArea> areas = roofAreasOf(onSection.plan, onSection.plan.floors[0].id);
    REQUIRE(areas.size() == 1);
    RoofSection section;
    section.id = "rf1";
    section.floor = onSection.plan.floors[0].id;
    section.x = areas[0].labelPoint.x;
    section.y = areas[0].labelPoint.y;
    section.settings = onSection.plan.roof;
    section.settings.covering = thatch();
    onSection.plan.roofSections.push_back(section);
    CHECK(coveringMaker().listedFor(onSection));
    const PartOutput sectionOut = coveringParts(onSection);
    REQUIRE(sectionOut.parts.size() == 1);
    CHECK(sectionOut.parts[0].id == "rf1");
}

TEST_CASE("a thatched cottage builds its thatch with the build plan", "[core][thatch]")
{
    const Project project = cottage("gable", true);
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    REQUIRE_FALSE(plan.floorParts.empty());
    CHECK(partsOfKind(plan.floorParts[0], "roof_thatch") == 1);
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code != "part_invalid");
}

TEST_CASE("an unknown covering keeps the plain covering and is reported", "[core][thatch]")
{
    Project project = cottage("gable", true);
    project.plan.roof.covering->type = "reed_bundles";
    const FloorRoofs roofs = floorRoofs(project.plan, 0, kOneLevel);
    REQUIRE(roofs.roofs.size() == 1);
    CHECK_FALSE(facesOf(roofs.roofs, RoofPart::Covering).empty());
    const PartOutput out = coveringParts(project);
    CHECK(out.parts.empty());
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "roof_covering_unknown");
    CHECK(out.problems[0].severity == BuildSeverity::Warning);
}

TEST_CASE("the covering takes the section's material when it has none", "[core][thatch]")
{
    Project project = cottage("gable", false);
    const std::vector<RoofArea> areas = roofAreasOf(project.plan, project.plan.floors[0].id);
    REQUIRE(areas.size() == 1);
    RoofSection section;
    section.id = "rf1";
    section.floor = project.plan.floors[0].id;
    section.x = areas[0].labelPoint.x;
    section.y = areas[0].labelPoint.y;
    section.settings = project.plan.roof;
    section.settings.covering = thatch();
    section.material = "straw";
    project.plan.roofSections.push_back(section);
    const PartOutput out = coveringParts(project);
    REQUIRE(out.parts.size() == 1);
    REQUIRE_FALSE(out.parts[0].faces.empty());
    CHECK(out.parts[0].faces[0].slot.find("straw") != std::string::npos);

    project.plan.roofSections[0].settings.covering->material = "reed";
    const PartOutput own = coveringParts(project);
    REQUIRE(own.parts.size() == 1);
    CHECK(own.parts[0].faces[0].slot.find("reed") != std::string::npos);
}

TEST_CASE("the roof covering command sets and clears the covering with undo", "[core][thatch]")
{
    Project project = cottage("gable", false);
    SetRoofCoveringCommand set("default", thatch(0.4, 0.2));
    REQUIRE(set.apply(project).ok());
    REQUIRE(project.plan.roof.covering.has_value());
    CHECK(project.plan.roof.covering->thickness == 0.4);
    CHECK(project.plan.roof.type == "gable");
    CHECK(set.changes() == Change::Roofs);
    CHECK(checkPlan(project.plan).ok());
    set.undo(project);
    CHECK_FALSE(project.plan.roof.covering.has_value());

    SetRoofCoveringCommand missing("rf9", thatch());
    CHECK(missing.apply(project).code == ErrorCode::NotFound);

    RoofCovering unknown = thatch();
    unknown.type = "reed_bundles";
    SetRoofCoveringCommand refused("default", unknown);
    CHECK(refused.apply(project).code == ErrorCode::InvalidValue);
    CHECK_FALSE(project.plan.roof.covering.has_value());
    SetRoofCoveringCommand tooThin("default", thatch(0.01, 0.0));
    CHECK(tooThin.apply(project).code == ErrorCode::InvalidValue);

    const std::vector<RoofArea> areas = roofAreasOf(project.plan, project.plan.floors[0].id);
    REQUIRE(areas.size() == 1);
    AddRoofSectionCommand add(project.plan.floors[0].id, areas[0].labelPoint.x, areas[0].labelPoint.y,
                              project.plan.roof);
    REQUIRE(add.apply(project).ok());
    const Id entry = add.newSectionId();
    SetRoofCoveringCommand onEntry(entry, thatch());
    REQUIRE(onEntry.apply(project).ok());
    CHECK(onEntry.floorId() == project.plan.floors[0].id);
    REQUIRE(findRoofSection(project.plan, entry)->settings.covering.has_value());
    SetRoofCoveringCommand clear(entry, std::nullopt);
    REQUIRE(clear.apply(project).ok());
    CHECK_FALSE(findRoofSection(project.plan, entry)->settings.covering.has_value());
    clear.undo(project);
    CHECK(findRoofSection(project.plan, entry)->settings.covering.has_value());
}

TEST_CASE("a thatched cone on a round tower rises to its pitch with no rolls between its segments", "[core][thatch][cone]")
{
    for (const int arcs : {2, 3, 4, 8, 16}) {
        INFO(arcs << " arcs");
        const Project project = thatchedTower(arcs);
        const FloorRoofs roofs = floorRoofs(project.plan, 0, kOneLevel);
        REQUIRE(roofs.roofs.size() == 1);
        CHECK(roofs.roofs[0].type == "cone");
        CHECK(roofs.problems.empty());

        // The cone stands as high above its base as the pitch reaches over the outer face, about 3.15 m at 45
        // degrees: no less than over the nearest straight segment of that face.
        Project plain = project;
        plain.plan.roof.covering.reset();
        const std::vector<RoofFace> covering = facesOf(floorRoofs(plain.plan, 0, kOneLevel).roofs, RoofPart::Covering);
        REQUIRE(covering.size() >= 16);
        const double base = floorRise(project.plan.floors[0]);
        CHECK(topOf(covering) <= base + 3.15 + 1e-6);
        CHECK(topOf(covering) >= base + 3.0 * std::cos(kArcMaxSegmentAngle / 2.0) + 0.15 - 1e-6);

        // One smooth rounded front round the eaves, one section for each segment, and no ridge or hip roll: the
        // segments meet far below the roll angle.
        const PartOutput out = coveringParts(project);
        REQUIRE(out.parts.size() == 1);
        const BuildPart& part = out.parts[0];
        CHECK(part.faces.size() == covering.size());
        REQUIRE(part.sweeps.size() == 1);
        CHECK(part.sweeps[0].sweep.closed);
        CHECK(part.sweeps[0].sweep.sections.size() == covering.size());
        checkSweeps(part);
    }
}

TEST_CASE("a point in the middle of a straight eave gets no section of the front", "[core][thatch]")
{
    // The 24 sided hut's eaves come with one extra point on a straight edge; the front still has one section for
    // each corner.
    const Project project = roundHut(true);
    const PartOutput out = coveringParts(project);
    REQUIRE(out.parts.size() == 1);
    REQUIRE(out.parts[0].sweeps.size() == 1);
    const std::vector<std::vector<Vec3>>& sections = out.parts[0].sweeps[0].sweep.sections;
    CHECK(sections.size() == 24);
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const Vec3 a = sections[(i + sections.size() - 1) % sections.size()].front();
        const Vec3 b = sections[i].front();
        const Vec3 c = sections[(i + 1) % sections.size()].front();
        const double turn = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        CHECK(std::fabs(turn) > 1e-4);
    }
}
