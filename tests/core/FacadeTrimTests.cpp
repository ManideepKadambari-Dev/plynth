#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/FacadeTrim.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/BandCommands.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FrameCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/Facade.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square with its inner faces in room r1, so only the outer faces look into no room.
Project squareWithRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A band 0.2 high and 0.1 deep with its bottom 1 m up.
FacadeBand plainBand()
{
    FacadeBand b;
    b.height = 1.0;
    b.profileHeight = 0.2;
    b.profileDepth = 0.1;
    return b;
}

// The square with a band added by a command, and the band's id.
Project projectWithBand(const FacadeBand& band, Id& id)
{
    Project p = squareWithRoom();
    AddBandCommand add("f1", band);
    test::requireOk(add.apply(p));
    id = add.newBandId();
    return p;
}

// A window 1.2 wide and 1.2 high with its sill 0.8 up, centred at 2 m along wall w1.
Opening windowOnW1()
{
    Opening o;
    o.wall = "w1";
    o.offset = 2.0;
    o.type = OpeningType::Window;
    o.width = 1.2;
    o.height = 1.2;
    o.sill = 0.8;
    return o;
}

// The square with the window added by a command, and its id.
Project projectWithWindow(Id& id)
{
    Project p = squareWithRoom();
    AddOpeningCommand add(windowOnW1());
    test::requireOk(add.apply(p));
    id = add.openingId();
    return p;
}

// The part the first floor got for an id. Null when there is none.
const BuildPart* partFor(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

// A frame on the wall w1 of the square, from x 1 to 3, over the one floor.
FacadeFrame frameOnW1()
{
    FacadeFrame f;
    f.wall = "w1";
    f.start = 1.0;
    f.end = 3.0;
    f.fromFloor = "f1";
    f.toFloor = "f1";
    return f;
}

// The part the site got for an id. Null when there is none.
const BuildPart* sitePartFor(const BuildPlan& plan, const Id& id)
{
    for (const BuildPart& part : plan.siteParts) {
        if (part.id == id && part.kind == "frame") return &part;
    }
    return nullptr;
}

// The first problem with a code about an object. Null when there is none.
const BuildProblem* problemFor(const BuildPlan& plan, const std::string& code, const Id& object)
{
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code && p.object == object) return &p;
    }
    return nullptr;
}

// The extent of every point of some sweeps.
struct Extent {
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, z0 = 1e300, z1 = -1e300;
};
Extent extentOf(const std::vector<PartSweep>& sweeps)
{
    Extent e;
    for (const PartSweep& s : sweeps) {
        for (const auto& section : s.sweep.sections) {
            for (const Vec3& p : section) {
                e.x0 = std::min(e.x0, p.x);
                e.x1 = std::max(e.x1, p.x);
                e.y0 = std::min(e.y0, p.y);
                e.y1 = std::max(e.y1, p.y);
                e.z0 = std::min(e.z0, p.z);
                e.z1 = std::max(e.z1, p.z);
            }
        }
    }
    return e;
}

}

TEST_CASE("the FacadeTrim contract accepts a default object", "[core][facade]")
{
    CHECK(checkBandValues(FacadeBand{}, "/test").ok());
    CHECK(checkSurroundValues(OpeningSurround{}, "/test").ok());
}

TEST_CASE("band values are checked", "[core][band]")
{
    const auto refused = [](auto change) {
        FacadeBand b = plainBand();
        change(b);
        return checkBandValues(b, "").code == ErrorCode::InvalidValue;
    };
    CHECK(checkBandValues(plainBand(), "").ok());
    CHECK(refused([](FacadeBand& b) { b.profileHeight = 0.0; }));
    CHECK(refused([](FacadeBand& b) { b.profileHeight = 3.0; }));
    CHECK(refused([](FacadeBand& b) { b.profileDepth = 0.0; }));
    CHECK(refused([](FacadeBand& b) { b.profileDepth = 2.0; }));
    CHECK(refused([](FacadeBand& b) { b.height = -1.0; }));
    CHECK(refused([](FacadeBand& b) { b.height = 500.0; }));
    CHECK(refused([](FacadeBand& b) { b.height = std::nan(""); }));
    CHECK(refused([](FacadeBand& b) { b.profile = "bad name!"; }));
    CHECK(refused([](FacadeBand& b) { b.material = "bad name!"; }));
    const Status where = checkBandValues([] { FacadeBand b; b.profileDepth = 9.0; return b; }(), "/floors/0/bands/0");
    CHECK(where.where == "/floors/0/bands/0/profile_depth");
}

TEST_CASE("surround values are checked", "[core][surround]")
{
    const auto refused = [](auto change) {
        OpeningSurround s;
        change(s);
        return checkSurroundValues(s, "").code == ErrorCode::InvalidValue;
    };
    CHECK(refused([](OpeningSurround& s) { s.depth = 0.0; }));
    CHECK(refused([](OpeningSurround& s) { s.depth = 3.0; }));
    CHECK(refused([](OpeningSurround& s) { s.width = 0.0; }));
    CHECK(refused([](OpeningSurround& s) { s.width = 2.5; }));
    CHECK(refused([](OpeningSurround& s) { s.profile = "bad name!"; }));
    CHECK(refused([](OpeningSurround& s) { s.material = "bad name!"; }));
    CHECK(refused([](OpeningSurround& s) { s.depth = std::nan(""); }));
}

TEST_CASE("the string course and cornice profiles are registered", "[core][band]")
{
    for (const char* id : {"string_course", "cornice"}) {
        const TrimProfile* p = findTrimProfile(id);
        REQUIRE(p != nullptr);
        CHECK(p->builtIn());
        const std::vector<Vec2> outline = p->outline(0.3, 0.2);
        CHECK(outline.size() >= 6);
    }
}

TEST_CASE("a band runs round the whole outside as one mitred loop", "[core][band][parts]")
{
    Id id;
    Project p = projectWithBand(plainBand(), id);
    test::requirePlanValid(p.plan);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "band");
    REQUIRE(part);
    CHECK(part->object == "f1_" + id + "_Band");
    CHECK_FALSE(part->bevel);
    REQUIRE(part->sweeps.size() == 1);
    CHECK(part->sweeps[0].sweep.closed);
    CHECK(part->sweeps[0].sweep.sections.size() >= 4);
    const Extent e = extentOf(part->sweeps);
    CHECK(e.x0 == Approx(-0.2));
    CHECK(e.x1 == Approx(4.2));
    CHECK(e.y0 == Approx(-4.2));
    CHECK(e.y1 == Approx(0.2));
    CHECK(e.z0 == Approx(1.0));
    CHECK(e.z1 == Approx(1.2));
    CHECK(problemFor(plan, "band_no_face", id) == nullptr);
}

TEST_CASE("a band on one wall is a straight run that ends square", "[core][band][parts]")
{
    FacadeBand band = plainBand();
    band.walls = {"w1"};
    Id id;
    Project p = projectWithBand(band, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "band");
    REQUIRE(part);
    REQUIRE(part->sweeps.size() == 1);
    CHECK_FALSE(part->sweeps[0].sweep.closed);
    const Extent e = extentOf(part->sweeps);
    CHECK(e.y1 == Approx(0.2));
    CHECK(e.y0 == Approx(0.09));
}

TEST_CASE("a band is broken where an opening crosses its height", "[core][band][parts]")
{
    Project p = squareWithRoom();
    AddOpeningCommand addWindow(windowOnW1());
    test::requireOk(addWindow.apply(p));
    FacadeBand band = plainBand();
    band.walls = {"w1"};
    AddBandCommand add("f1", band);
    test::requireOk(add.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, add.newBandId(), "band");
    REQUIRE(part);
    CHECK(part->sweeps.size() == 2);
    for (const PartSweep& s : part->sweeps) {
        for (const auto& section : s.sweep.sections) {
            for (const Vec3& point : section) CHECK((point.x <= 1.4 + 1e-6 || point.x >= 2.6 - 1e-6));
        }
    }
    const Extent e = extentOf(part->sweeps);
    CHECK(e.x0 == Approx(-0.1).margin(1e-6));
    CHECK(e.x1 == Approx(4.1).margin(1e-6));

    FacadeBand low = plainBand();
    low.walls = {"w1"};
    low.height = 0.1;
    AddBandCommand addLow("f1", low);
    test::requireOk(addLow.apply(p));
    const BuildPlan again = makeBuildPlan(p, {});
    const BuildPart* plain = partFor(again, addLow.newBandId(), "band");
    REQUIRE(plain);
    CHECK(plain->sweeps.size() == 1);
}

TEST_CASE("a cornice sits at the top of the walls", "[core][band][parts]")
{
    FacadeBand band;
    band.kind = BandKind::Cornice;
    band.profile = "cornice";
    band.profileHeight = 0.3;
    band.profileDepth = 0.25;
    Id id;
    Project p = projectWithBand(band, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "band");
    REQUIRE(part);
    CHECK(part->object == "f1_" + id + "_Cornice");
    REQUIRE(part->sweeps.size() == 1);
    const double top = wallHeight(p.plan.floors[0], p.plan.floors[0].walls[0]);
    const Extent e = extentOf(part->sweeps);
    CHECK(e.z1 == Approx(top));
    CHECK(e.z0 == Approx(top - 0.3));
    CHECK(e.x0 == Approx(-0.35));
}

TEST_CASE("a band a wall cannot carry, a missing wall and a missing profile are reported", "[core][band][parts]")
{
    FacadeBand high = plainBand();
    high.height = 5.0;
    Id highId;
    Project p = projectWithBand(high, highId);
    BuildPlan plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, highId, "band") == nullptr);
    const BuildProblem* none = problemFor(plan, "band_no_face", highId);
    REQUIRE(none);
    CHECK(none->severity == BuildSeverity::Warning);
    CHECK(none->floor == "f1");

    Floor& floor = p.plan.floors[0];
    FacadeBand gone = plainBand();
    gone.id = "bdgone";
    gone.walls = {"w9"};
    FacadeBand some = plainBand();
    some.id = "bdsome";
    some.walls = {"w9", "w1"};
    FacadeBand odd = plainBand();
    odd.id = "bdodd";
    odd.profile = "no_such_profile";
    floor.bands.push_back(gone);
    floor.bands.push_back(some);
    floor.bands.push_back(odd);
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, "bdgone", "band") == nullptr);
    REQUIRE(problemFor(plan, "band_wall_missing", "bdgone"));
    CHECK(problemFor(plan, "band_wall_missing", "bdgone")->message.find("left out") != std::string::npos);
    CHECK(partFor(plan, "bdsome", "band") != nullptr);
    REQUIRE(problemFor(plan, "band_wall_missing", "bdsome"));
    CHECK(problemFor(plan, "band_wall_missing", "bdsome")->message.find("skips") != std::string::npos);
    CHECK(partFor(plan, "bdodd", "band") != nullptr);
    CHECK(problemFor(plan, "band_profile_missing", "bdodd") != nullptr);
}

TEST_CASE("deleting a wall a band lists leaves the band and the build reports it", "[core][band][commands]")
{
    FacadeBand band = plainBand();
    band.walls = {"w1"};
    Id id;
    Project p = projectWithBand(band, id);
    const Project before = p;
    const std::vector<Id> wall = {"w1"};
    DeleteBuild del = makeDeleteCommand(p.plan, wall);
    test::requireOk(del.status);
    REQUIRE(del.command);
    test::requireOk(del.command->apply(p));
    REQUIRE(p.plan.floors[0].bands.size() == 1);
    test::requirePlanValid(p.plan);
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(problemFor(plan, "band_wall_missing", id) != nullptr);
    del.command->undo(p);
    CHECK(p == before);
}

TEST_CASE("a plan without bands and surrounds builds no trim parts and writes no keys", "[core][band][surround]")
{
    Project p = squareWithRoom();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) {
        CHECK(part.kind != "band");
        CHECK(part.kind != "surround");
    }
    const Json json = planToJson(p.plan);
    CHECK_FALSE(json["floors"][0].contains("bands"));
}

TEST_CASE("a surround is a box frame round the opening on the outside face", "[core][surround][parts]")
{
    Id id;
    Project p = projectWithWindow(id);
    OpeningSurround s;
    s.depth = 0.3;
    s.width = 0.15;
    SetOpeningSurroundCommand set(id, s);
    test::requireOk(set.apply(p));
    test::requirePlanValid(p.plan);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "surround");
    REQUIRE(part);
    CHECK(part->object == "f1_" + id + "_Surround");
    REQUIRE(part->sweeps.size() == 1);
    CHECK(part->sweeps[0].sweep.closed);
    const Extent e = extentOf(part->sweeps);
    CHECK(e.y1 == Approx(0.4));
    CHECK(e.x0 == Approx(1.25));
    CHECK(e.x1 == Approx(2.75));
    CHECK(e.z0 == Approx(0.65));
    CHECK(e.z1 == Approx(2.15));
}

TEST_CASE("a surround with no bottom is an open arch and follows the chosen side and profile", "[core][surround][parts]")
{
    Id id;
    Project p = projectWithWindow(id);
    OpeningSurround s;
    s.bottom = false;
    s.profile = "classic";
    SetOpeningSurroundCommand set(id, s);
    test::requireOk(set.apply(p));
    BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "surround");
    REQUIRE(part);
    REQUIRE(part->sweeps.size() == 1);
    CHECK_FALSE(part->sweeps[0].sweep.closed);
    CHECK(extentOf(part->sweeps).z0 == Approx(0.8));
    CHECK(extentOf(part->sweeps).y1 == Approx(0.35));

    s.side = WallSide::Right;
    SetOpeningSurroundCommand inside(id, s);
    test::requireOk(inside.apply(p));
    plan = makeBuildPlan(p, {});
    part = partFor(plan, id, "surround");
    REQUIRE(part);
    CHECK(extentOf(part->sweeps).y0 == Approx(-0.35));
    CHECK(extentOf(part->sweeps).y1 < 0.0);

    s.profile = "no_such_profile";
    SetOpeningSurroundCommand odd(id, s);
    test::requireOk(odd.apply(p));
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id, "surround") != nullptr);
    CHECK(problemFor(plan, "surround_profile_missing", id) != nullptr);
}

TEST_CASE("a surround on an arched opening follows its shape", "[core][surround][parts]")
{
    Project p = squareWithRoom();
    Opening o = windowOnW1();
    o.shape = "round_arch";
    AddOpeningCommand add(o);
    test::requireOk(add.apply(p));
    SetOpeningSurroundCommand set(add.openingId(), OpeningSurround{});
    test::requireOk(set.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, add.openingId(), "surround");
    REQUIRE(part);
    REQUIRE(part->sweeps.size() == 1);
    CHECK(part->sweeps[0].sweep.sections.size() > 8);
}

TEST_CASE("band commands add, change, merge, remove and undo", "[commands][band]")
{
    Project p = squareWithRoom();
    const Project before = p;
    FacadeBand band = plainBand();
    band.id = "ignored";
    AddBandCommand add("f1", band);
    CHECK(add.name() == "Add band");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId() == "f1");
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].bands.size() == 1);
    const Id id = add.newBandId();
    CHECK(id.rfind("bd", 0) == 0);
    CHECK(p.plan.floors[0].bands[0].id == id);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);

    FacadeBand values = plainBand();
    values.profile = "string_course";
    values.walls = {"w2"};
    SetBandCommand set(id, values, 7);
    test::requireOk(set.apply(p));
    const FacadeBand* changed = findBand(p.plan.floors[0], id);
    REQUIRE(changed);
    CHECK(changed->id == id);
    CHECK(changed->profile == "string_course");
    SetBandCommand next(id, plainBand(), 7);
    CHECK(set.mergeWith(next));
    SetBandCommand other(id, plainBand(), 8);
    CHECK_FALSE(set.mergeWith(other));
    set.undo(p);
    CHECK(p == after);

    RemoveBandCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].bands.empty());
    remove.undo(p);
    CHECK(p == after);
}

TEST_CASE("band commands refuse an unknown floor, wall or band and bad values", "[commands][band]")
{
    Project p = squareWithRoom();
    const Project before = p;
    AddBandCommand nowhere("f9", plainBand());
    CHECK(nowhere.apply(p).code == ErrorCode::NotFound);
    FacadeBand noWall = plainBand();
    noWall.walls = {"w99"};
    AddBandCommand wallless("f1", noWall);
    CHECK(wallless.apply(p).code == ErrorCode::NotFound);
    FacadeBand bad = plainBand();
    bad.profileHeight = 9.0;
    AddBandCommand tall("f1", bad);
    CHECK(tall.apply(p).code == ErrorCode::InvalidValue);
    SetBandCommand missing("bd_none", plainBand());
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);
}

TEST_CASE("the opening surround command sets, clears, merges and undoes", "[commands][surround]")
{
    Id id;
    Project p = projectWithWindow(id);
    const Project before = p;
    OpeningSurround s;
    s.depth = 0.5;
    s.material = "concrete";
    SetOpeningSurroundCommand set(id, s, 3);
    CHECK(set.changes() == (Change::Openings | Change::Outdoor));
    test::requireOk(set.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].openings[0].surround.has_value());
    CHECK(p.plan.floors[0].openings[0].surround->depth == 0.5);
    CHECK(set.floorId() == "f1");
    OpeningSurround more = s;
    more.depth = 0.6;
    SetOpeningSurroundCommand next(id, more, 3);
    CHECK(set.mergeWith(next));
    SetOpeningSurroundCommand otherDrag(id, more, 4);
    CHECK_FALSE(set.mergeWith(otherDrag));
    set.undo(p);
    CHECK(p == before);

    SetOpeningSurroundCommand clear(id, std::nullopt);
    test::requireOk(set.apply(p));
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.floors[0].openings[0].surround.has_value());
    clear.undo(p);
    CHECK(p.plan.floors[0].openings[0].surround.has_value());

    OpeningSurround bad;
    bad.depth = 9.0;
    SetOpeningSurroundCommand refused(id, bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    SetOpeningSurroundCommand missing("o_none", s);
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("bands and surrounds round trip through the plan file and fit the schema", "[core][band][surround][schema]")
{
    Id windowId;
    Project p = projectWithWindow(windowId);
    FacadeBand band = plainBand();
    band.kind = BandKind::Cornice;
    band.profile = "cornice";
    band.walls = {"w1", "w3"};
    band.material = "stone";
    AddBandCommand add("f1", band);
    test::requireOk(add.apply(p));
    OpeningSurround s;
    s.depth = 0.4;
    s.width = 0.2;
    s.side = WallSide::Left;
    s.profile = "classic";
    s.bottom = false;
    s.material = "concrete";
    SetOpeningSurroundCommand set(windowId, s);
    test::requireOk(set.apply(p));

    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("bands"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(read.plan.floors[0].openings[0].surround == s);
    CHECK(read.plan.floors[0].bands[0].kind == BandKind::Cornice);
}

TEST_CASE("a surround deeper than a few centimetres gets collision hulls", "[core][surround][parts]")
{
    Id id;
    Project p = projectWithWindow(id);
    OpeningSurround s;
    s.depth = 0.3;
    SetOpeningSurroundCommand deep(id, s);
    test::requireOk(deep.apply(p));
    BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "surround");
    REQUIRE(part);
    CHECK(part->hulls.size() >= 4);
    for (const auto& hull : part->hulls) CHECK(hull.size() >= 4);

    s.depth = 0.04;
    SetOpeningSurroundCommand shallow(id, s);
    test::requireOk(shallow.apply(p));
    plan = makeBuildPlan(p, {});
    part = partFor(plan, id, "surround");
    REQUIRE(part);
    CHECK(part->hulls.empty());
}

TEST_CASE("frame values and floors are checked", "[core][frame]")
{
    Project p = squareWithRoom();
    CHECK(checkFrame(p.plan, frameOnW1()).ok());
    const auto refused = [&](auto change, ErrorCode code) {
        FacadeFrame f = frameOnW1();
        change(f);
        return checkFrame(p.plan, f).code == code;
    };
    CHECK(refused([](FacadeFrame& f) { f.depth = 0.0; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.depth = 5.0; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.thickness = 0.0; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.start = -1.0; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.end = f.start; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.material = "bad name!"; }, ErrorCode::InvalidValue));
    CHECK(refused([](FacadeFrame& f) { f.fromFloor = "f9"; }, ErrorCode::NotFound));
    CHECK(refused([](FacadeFrame& f) { f.wall = "w99"; }, ErrorCode::NotFound));
}

TEST_CASE("a frame is one open box on the wall with collision", "[core][frame][parts]")
{
    Project p = squareWithRoom();
    AddFrameCommand add(frameOnW1());
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    const Id id = add.newFrameId();
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = sitePartFor(plan, id);
    REQUIRE(part);
    CHECK(part->object == id + "_Frame");
    CHECK_FALSE(part->bevel);
    REQUIRE(part->prisms.size() == 4);
    CHECK(part->collision.size() == 4);
    const double top = floorRise(p.plan.floors[0]);
    double x0 = 1e300, x1 = -1e300, y1 = -1e300, z0 = 1e300, z1 = -1e300;
    for (const PartPrism& prism : part->prisms) {
        for (const Vec2& v : prism.outline) {
            x0 = std::min(x0, v.x);
            x1 = std::max(x1, v.x);
            y1 = std::max(y1, v.y);
        }
        z0 = std::min(z0, prism.bottom);
        z1 = std::max(z1, prism.top);
    }
    CHECK(x0 == Approx(1.0));
    CHECK(x1 == Approx(3.0));
    CHECK(y1 == Approx(0.7));
    CHECK(z0 == Approx(0.0));
    CHECK(z1 == Approx(top));
    CHECK(problemFor(plan, "frame_outside_wall", id) == nullptr);
}

TEST_CASE("a frame without top and bottom is two sides, and a shallow one has no collision", "[core][frame][parts]")
{
    Project p = squareWithRoom();
    FacadeFrame f = frameOnW1();
    f.top = false;
    f.bottom = false;
    f.depth = 0.04;
    AddFrameCommand add(f);
    test::requireOk(add.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = sitePartFor(plan, add.newFrameId());
    REQUIRE(part);
    CHECK(part->prisms.size() == 2);
    CHECK(part->collision.empty());
}

TEST_CASE("a frame is cut to its wall or left out, and reported", "[core][frame][parts]")
{
    Project p = squareWithRoom();
    FacadeFrame f = frameOnW1();
    f.end = 9.0;
    AddFrameCommand add(f);
    test::requireOk(add.apply(p));
    FacadeFrame off = frameOnW1();
    off.id = "frgone";
    off.start = 6.0;
    off.end = 8.0;
    FacadeFrame lost = frameOnW1();
    lost.id = "frlost";
    lost.wall = "w99";
    FacadeFrame floorless = frameOnW1();
    floorless.id = "frfloor";
    floorless.toFloor = "f9";
    p.plan.frames.push_back(off);
    p.plan.frames.push_back(lost);
    p.plan.frames.push_back(floorless);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* cut = sitePartFor(plan, add.newFrameId());
    REQUIRE(cut);
    double x1 = -1e300;
    for (const PartPrism& prism : cut->prisms) {
        for (const Vec2& v : prism.outline) x1 = std::max(x1, v.x);
    }
    CHECK(x1 == Approx(4.0));
    CHECK(problemFor(plan, "frame_outside_wall", add.newFrameId()) != nullptr);
    CHECK(sitePartFor(plan, "frgone") == nullptr);
    CHECK(problemFor(plan, "frame_outside_wall", "frgone") != nullptr);
    CHECK(sitePartFor(plan, "frlost") == nullptr);
    CHECK(problemFor(plan, "frame_wall_missing", "frlost") != nullptr);
    CHECK(sitePartFor(plan, "frfloor") == nullptr);
    CHECK(problemFor(plan, "frame_floor_missing", "frfloor") != nullptr);
}

TEST_CASE("frame commands add, change, merge, remove and undo", "[commands][frame]")
{
    Project p = squareWithRoom();
    const Project before = p;
    FacadeFrame f = frameOnW1();
    f.id = "ignored";
    AddFrameCommand add(f);
    CHECK(add.name() == "Add frame");
    CHECK(add.changes() == (Change::Outdoor | Change::Walls));
    test::requireOk(add.apply(p));
    REQUIRE(p.plan.frames.size() == 1);
    const Id id = add.newFrameId();
    CHECK(id.rfind("fr", 0) == 0);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);

    FacadeFrame values = frameOnW1();
    values.depth = 1.0;
    values.top = false;
    SetFrameCommand set(id, values, 5);
    test::requireOk(set.apply(p));
    CHECK(findFrame(p.plan, id)->depth == 1.0);
    CHECK(findFrame(p.plan, id)->id == id);
    SetFrameCommand next(id, frameOnW1(), 5);
    CHECK(set.mergeWith(next));
    SetFrameCommand other(id, frameOnW1(), 6);
    CHECK_FALSE(set.mergeWith(other));
    set.undo(p);
    CHECK(p == after);

    FacadeFrame bad = frameOnW1();
    bad.depth = 9.0;
    SetFrameCommand refused(id, bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    SetFrameCommand missing("fr_none", frameOnW1());
    CHECK(missing.apply(p).code == ErrorCode::NotFound);

    RemoveFrameCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.frames.empty());
    remove.undo(p);
    CHECK(p == after);
    RemoveFrameCommand none("fr_none");
    CHECK(none.apply(p).code == ErrorCode::NotFound);

    FacadeFrame wallless = frameOnW1();
    wallless.wall = "w99";
    AddFrameCommand noWall(wallless);
    CHECK(noWall.apply(p).code == ErrorCode::NotFound);
    FacadeFrame floorless = frameOnW1();
    floorless.fromFloor = "f9";
    AddFrameCommand noFloor(floorless);
    CHECK(noFloor.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("frames round trip through the plan file and fit the schema", "[core][frame][schema]")
{
    Project p = squareWithRoom();
    CHECK_FALSE(planToJson(p.plan).contains("frames"));
    FacadeFrame f = frameOnW1();
    f.side = WallSide::Left;
    f.depth = 0.8;
    f.thickness = 0.25;
    f.top = false;
    f.material = "concrete";
    AddFrameCommand add(f);
    test::requireOk(add.apply(p));
    const Json json = planToJson(p.plan);
    REQUIRE(json.contains("frames"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    REQUIRE(read.plan.frames.size() == 1);
    CHECK_FALSE(read.plan.frames[0].top);
    CHECK(read.plan.frames[0].bottom);

    Json bad = json;
    bad["frames"][0]["depth"] = 9.0;
    CHECK_FALSE(planFromJson(bad).status.ok());
    bad = json;
    bad["frames"][0]["colour"] = "red";
    CHECK_FALSE(planFromJson(bad).status.ok());
}

TEST_CASE("a band stops short of the glass of a corner window on both walls", "[core][band][corner][parts]")
{
    Project p = squareWithRoom();
    CornerWindow corner;
    corner.point = "p2";
    AddCornerWindowCommand addCorner(corner);
    test::requireOk(addCorner.apply(p));
    Id id;
    AddBandCommand add("f1", plainBand());
    test::requireOk(add.apply(p));
    id = add.newBandId();
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id, "band");
    REQUIRE(part);
    REQUIRE_FALSE(part->sweeps.empty());
    for (const PartSweep& s : part->sweeps) {
        for (const auto& section : s.sweep.sections) {
            for (const Vec3& point : section) CHECK_FALSE((std::fabs(point.x - 4.0) < 0.3 && std::fabs(point.y) < 0.3));
        }
    }
}
