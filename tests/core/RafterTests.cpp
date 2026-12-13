#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Rafters.h>
#include <plynth/core/commands/PartAssetCommands.h>
#include <plynth/core/commands/RoofEaveCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A 10 by 8 metre house of one room with the given roof type, pitch 30, overhang 0.5, rafters at their defaults
// (unless rafters is false) and the given eave lift.
Project house(const std::string& type, bool rafters = true, double lift = 0.0)
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 10.0, 0.0, 0.0}, {"p3", 10.0, 8.0, 0.0}, {"p4", 0.0, 8.0, 0.0}};
    const char* ends[4][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p1"}};
    Room room;
    room.id = "r1";
    for (int i = 0; i < 4; ++i) {
        Wall wall;
        wall.id = "w" + std::to_string(i + 1);
        wall.from = ends[i][0];
        wall.to = ends[i][1];
        wall.thickness = 0.2;
        f.walls.push_back(wall);
        room.walls.push_back(wall.id);
    }
    f.rooms = {room};
    p.plan.roof.type = type;
    p.plan.roof.pitch = 30.0;
    p.plan.roof.overhang = 0.5;
    p.plan.roof.eaveLift = lift;
    if (rafters) p.plan.roof.rafters = ExposedRafters{};
    return p;
}

// An L shaped house of one room with a hip roof, pitch 30, overhang 0.5 and rafters at their defaults: a 10 by 4
// metre wing along plan x and a 4 by 4 metre wing on top of its left end, so the inward corner is at plan (4, 4).
Project ell()
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0},  {"p2", 10.0, 0.0, 0.0}, {"p3", 10.0, 4.0, 0.0},
                {"p4", 4.0, 4.0, 0.0},  {"p5", 4.0, 8.0, 0.0},  {"p6", 0.0, 8.0, 0.0}};
    const char* ends[6][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p5"}, {"p5", "p6"}, {"p6", "p1"}};
    Room room;
    room.id = "r1";
    for (int i = 0; i < 6; ++i) {
        Wall wall;
        wall.id = "w" + std::to_string(i + 1);
        wall.from = ends[i][0];
        wall.to = ends[i][1];
        wall.thickness = 0.2;
        f.walls.push_back(wall);
        room.walls.push_back(wall.id);
    }
    f.rooms = {room};
    p.plan.roof.type = "hip";
    p.plan.roof.pitch = 30.0;
    p.plan.roof.overhang = 0.5;
    p.plan.roof.rafters = ExposedRafters{};
    return p;
}

// A canopy 4 metres wide against the wall at plan y = 8, reaching 1.9 metres out, 2.4 metres up, with rafters.
Canopy porch()
{
    Canopy c;
    c.id = "cn1";
    c.outline = {{2.0, 7.9}, {6.0, 7.9}, {6.0, 10.0}, {2.0, 10.0}};
    c.height = 2.4;
    c.roof.rafters = ExposedRafters{};
    return c;
}

// A library with rafter assets: one of a rafter's size, one far too big.
BuildAssetSource beamLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/beam/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "beam") return sized(0.075, 0.6, 0.2);
        if (id == "huge_beam") return sized(5.0, 20.0, 5.0);
        return std::nullopt;
    };
}

// A part asset naming a catalog id.
PartAsset beam(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {0.075, 0.6, 0.2};
    return a;
}

// The rafter part of a floor with this id. Null when there is none.
const BuildPart* raftersOf(const BuildPlan& plan, const std::string& id)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind == "rafter" && part.id == id) return &part;
    }
    return nullptr;
}

// One rafter of a part as seen from above: the middle of its top face, the way it runs and its highest point.
struct Seen {
    std::array<Vec2, 4> corners;
    Vec2 middle;
    Vec2 run;
    double top = 0.0;
    double low = 0.0;
};

// The rafters of a part, read from their top faces (the first of each six).
std::vector<Seen> rafters(const BuildPart& part)
{
    std::vector<Seen> out;
    for (std::size_t i = 0; i + 5 < part.faces.size(); i += 6) {
        const std::vector<Vec3>& top = part.faces[i].outline;
        REQUIRE(top.size() == 4);
        Seen s;
        s.top = -1e300;
        s.low = 1e300;
        double longest = 0.0;
        for (std::size_t k = 0; k < 4; ++k) {
            s.corners[k] = {top[k].x, top[k].y};
            s.middle.x += top[k].x / 4.0;
            s.middle.y += top[k].y / 4.0;
            s.top = std::max(s.top, top[k].z);
            s.low = std::min(s.low, top[k].z);
            const Vec3& next = top[(k + 1) % 4];
            const double length = std::hypot(next.x - top[k].x, next.y - top[k].y);
            if (length > longest) {
                longest = length;
                s.run = {(next.x - top[k].x) / length, (next.y - top[k].y) / length};
            }
        }
        out.push_back(s);
    }
    return out;
}

// Says whether two rafters seen from above overlap.
bool overlap(const Seen& a, const Seen& b)
{
    for (const std::array<Vec2, 4>* shape : {&a.corners, &b.corners}) {
        for (std::size_t k = 0; k < 4; ++k) {
            const Vec2 p = (*shape)[k];
            const Vec2 q = (*shape)[(k + 1) % 4];
            const Vec2 axis{-(q.y - p.y), q.x - p.x};
            double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
            for (const Vec2& c : a.corners) {
                a0 = std::min(a0, c.x * axis.x + c.y * axis.y);
                a1 = std::max(a1, c.x * axis.x + c.y * axis.y);
            }
            for (const Vec2& c : b.corners) {
                b0 = std::min(b0, c.x * axis.x + c.y * axis.y);
                b1 = std::max(b1, c.x * axis.x + c.y * axis.y);
            }
            if (a1 <= b0 + 1e-9 || b1 <= a0 + 1e-9) return false;
        }
    }
    return true;
}

// Whether the build plan lists a problem with this code about this object.
bool hasProblem(const BuildPlan& plan, const std::string& code, const std::string& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The placements of the first floor with this role.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, const std::string& role)
{
    std::vector<PartAssetPlacement> out;
    if (plan.partAssets.empty()) return out;
    for (const PartAssetPlacement& p : plan.partAssets[0]) {
        if (p.role == role) out.push_back(p);
    }
    return out;
}

}

TEST_CASE("the exposed rafter defaults are valid", "[core][rafters][contract433]")
{
    CHECK(checkExposedRaftersValues(ExposedRafters{}, "").ok());
    CHECK(ExposedRafters{}.spacing == 0.6);
}

TEST_CASE("exposed rafter values are checked", "[core][rafters]")
{
    const auto refused = [](auto change, const std::string& where) {
        ExposedRafters r;
        change(r);
        const Status s = checkExposedRaftersValues(r, "/roof/rafters");
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK(s.where == where);
    };
    refused([](ExposedRafters& r) { r.spacing = 0.1; }, "/roof/rafters/spacing");
    refused([](ExposedRafters& r) { r.spacing = 4.0; }, "/roof/rafters/spacing");
    refused([](ExposedRafters& r) { r.width = 0.0; }, "/roof/rafters/width");
    refused([](ExposedRafters& r) { r.width = 0.4; r.spacing = 0.3; }, "/roof/rafters/width");
    refused([](ExposedRafters& r) { r.depth = 2.0; }, "/roof/rafters/depth");
    refused([](ExposedRafters& r) { r.tail = -0.1; }, "/roof/rafters/tail");
    refused([](ExposedRafters& r) { r.material = std::string(); }, "/roof/rafters/material");
}

TEST_CASE("a plan without rafters builds no rafter part and lists no rafter kind", "[core][rafters]")
{
    const Project p = house("gable", false);
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(raftersOf(plan, "roof") == nullptr);
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "exposed_rafters") CHECK_FALSE(maker->listedFor(p));
    }
}

TEST_CASE("a gable roof gets rafters along its two eaves, square to them, falling with the pitch", "[core][rafters]")
{
    const BuildPlan plan = makeBuildPlan(house("gable"), {});
    const BuildPart* part = raftersOf(plan, "roof");
    REQUIRE(part != nullptr);
    CHECK(part->object == "f1_roof_Rafters");
    CHECK(part->faces.size() % 6 == 0);
    const std::vector<Seen> all = rafters(*part);
    std::size_t north = 0;
    std::size_t south = 0;
    for (const Seen& r : all) {
        CHECK(std::fabs(r.run.x) < 1e-9);
        (r.middle.y > -4.0 ? north : south) += 1;
        const double fall = (r.top - r.low) / (0.5);
        CHECK(fall == Approx(std::tan(30.0 * std::numbers::pi / 180.0)).margin(1e-3));
    }
    CHECK(north == south);
    CHECK(north == 17);
}

TEST_CASE("a hip roof keeps every rafter along its four walls, clear of its hip lines", "[core][rafters]")
{
    // Over the overhang a hip line only crosses the square between a wall corner and its eaves corner, and every
    // rafter stands within its own wall's length, so none reaches a hip and each wall keeps all that fit: 17 along
    // each 10.2 m wall, as on the gable, and 14 along each 8.2 m end.
    const std::vector<Seen> gable = rafters(*raftersOf(makeBuildPlan(house("gable"), {}), "roof"));
    const BuildPlan plan = makeBuildPlan(house("hip"), {});
    const BuildPart* part = raftersOf(plan, "roof");
    REQUIRE(part != nullptr);
    const std::vector<Seen> hip = rafters(*part);
    std::size_t alongX = 0;
    std::size_t alongY = 0;
    for (const Seen& r : hip) (std::fabs(r.run.x) < 1e-9 ? alongX : alongY) += 1;
    CHECK(alongX == gable.size());
    CHECK(alongY == 28);
    for (const Seen& r : hip) {
        for (const Vec2& c : r.corners) {
            const bool pastX = c.x < -0.1 - 1e-6 || c.x > 10.1 + 1e-6;
            const bool pastY = c.y < -8.1 - 1e-6 || c.y > 0.1 + 1e-6;
            CHECK_FALSE((pastX && pastY));
        }
    }
    for (std::size_t i = 0; i < hip.size(); ++i) {
        for (std::size_t j = i + 1; j < hip.size(); ++j) CHECK_FALSE(overlap(hip[i], hip[j]));
    }
}

TEST_CASE("a hip roof leaves out rafters that would cross its valley line", "[core][rafters]")
{
    // The valley runs out from the inward corner of the walls, plan (4.1, 4.1), to the eaves corner 0.5 m further
    // out on the diagonal. A rafter nearer the corner than the overhang, plus half its width, would run under both
    // faces. Plan y is world -y.
    const BuildPlan plan = makeBuildPlan(ell(), {});
    const BuildPart* part = raftersOf(plan, "roof");
    REQUIRE(part != nullptr);
    const std::vector<Seen> all = rafters(*part);
    std::size_t onLong = 0;
    std::size_t onShort = 0;
    for (const Seen& r : all) {
        if (std::fabs(r.run.x) < 1e-9 && r.middle.x > 4.1 && r.middle.y < -4.1 && r.middle.y > -4.7) {
            ++onLong;
            CHECK(r.middle.x - 4.1 > 0.5);
        }
        if (std::fabs(r.run.y) < 1e-9 && r.middle.y < -4.1 && r.middle.x > 4.1 && r.middle.x < 4.7) {
            ++onShort;
            CHECK(-r.middle.y - 4.1 > 0.5);
        }
    }
    // Ten fit along the 6 m wall and seven along the 4 m wall; the one nearest the corner on each is left out.
    CHECK(onLong == 9);
    CHECK(onShort == 6);
    for (std::size_t i = 0; i < all.size(); ++i) {
        for (std::size_t j = i + 1; j < all.size(); ++j) CHECK_FALSE(overlap(all[i], all[j]));
    }
}

TEST_CASE("rafters are left out where lifted eaves curve the underside away from a straight line", "[core][rafters][eaves][roof246]")
{
    const std::vector<Seen> plain = rafters(*raftersOf(makeBuildPlan(house("hip"), {}), "roof"));
    // The most lift, where the curve under a corner rafter stands more than kBend off a straight line.
    const BuildPlan plan = makeBuildPlan(house("hip", true, 1.5), {});
    const BuildPart* part = raftersOf(plan, "roof");
    REQUIRE(part != nullptr);
    const std::vector<Seen> lifted = rafters(*part);
    // The rafters along the middle of each edge, where the eaves stay level, are kept; those on the lifted corners
    // are left out.
    CHECK_FALSE(lifted.empty());
    CHECK(lifted.size() < plain.size());
    for (const Seen& r : lifted) {
        bool matched = false;
        for (const Seen& p : plain) {
            if (std::hypot(p.middle.x - r.middle.x, p.middle.y - r.middle.y) < 1e-6) matched = true;
        }
        CHECK(matched);
    }
}

TEST_CASE("a canopy's rafters run out from the wall under its underside", "[core][rafters]")
{
    Project p = house("gable", false);
    p.plan.floors[0].canopies.push_back(porch());
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = raftersOf(plan, "cn1");
    REQUIRE(part != nullptr);
    const std::vector<Seen> all = rafters(*part);
    CHECK(all.size() == 7);
    for (const Seen& r : all) {
        CHECK(std::fabs(r.run.x) < 1e-9);
        CHECK(r.top == Approx(2.4).margin(1e-9));
        CHECK(r.low == Approx(2.4).margin(1e-9));
    }
}

TEST_CASE("the rafters host offers the rafter role on roofs and canopies that have rafters", "[core][rafters][partasset]")
{
    const PartAssetHost* host = nullptr;
    for (const PartAssetHost* h : allPartAssetHosts()) {
        if (h->id() == "rafters") host = h;
    }
    REQUIRE(host != nullptr);
    REQUIRE(host->roles().size() == 1);
    CHECK(host->roles()[0].role == "rafter");
    CHECK(host->roles()[0].fit == PartAssetFit::Box);

    Project withPorch = house("gable");
    withPorch.plan.floors[0].canopies.push_back(porch());
    CHECK(partAssetField(withPorch.plan, "cn1", "rafter") != nullptr);
    withPorch.plan.floors[0].canopies[0].roof.rafters.reset();
    CHECK(partAssetField(withPorch.plan, "cn1", "rafter") == nullptr);

    Project p = house("gable");
    CHECK(partAssetField(p.plan, "roof", "rafter") != nullptr);
    CHECK(partAssetField(p.plan, "roof", "post") == nullptr);
    CHECK(partAssetField(house("gable", false).plan, "roof", "rafter") == nullptr);

    SetPartAssetCommand set("roof", "rafter", beam("beam"));
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.roof.rafters->asset);
    CHECK(p.plan.roof.rafters->asset->id == "beam");
    test::requireOk(checkPlan(p.plan));
    set.undo(p);
    CHECK_FALSE(p.plan.roof.rafters->asset);
}

TEST_CASE("a rafter asset replaces every rafter, tilted with the roof", "[core][rafters][partasset]")
{
    const std::size_t count = rafters(*raftersOf(makeBuildPlan(house("gable"), {}), "roof")).size();
    Project p = house("gable");
    p.plan.roof.rafters->asset = beam("beam");
    const BuildPlan plan = makeBuildPlan(p, beamLibrary());
    CHECK(raftersOf(plan, "roof") == nullptr);
    const std::vector<PartAssetPlacement> placed = placementsOf(plan, "rafter");
    REQUIRE(placed.size() == count);
    CHECK(placed.front().object == "f1_roof_Rafter_01");
    for (const PartAssetPlacement& placement : placed) {
        CHECK(placement.kind == "rafter");
        CHECK(placement.part == "roof");
        CHECK(placement.build.asset == "beam");
        CHECK(placement.rotationX == Approx(30.0 * std::numbers::pi / 180.0).margin(1e-6));
    }
    CHECK_FALSE(hasProblem(plan, "part_asset_cannot_fit", "roof"));

    test::TempDir tmp("rafter-asset");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    REQUIRE(job["params"]["floors"][0].contains("part_assets"));
    CHECK(job["params"]["floors"][0]["part_assets"][0].contains("rotation_x"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("rafters fall back to Plynth's when their asset is missing", "[core][rafters][partasset]")
{
    const BuildPlan bare = makeBuildPlan(house("gable"), beamLibrary());
    Project p = house("gable");
    p.plan.roof.rafters->asset = beam("gone");
    const BuildPlan fallen = makeBuildPlan(p, beamLibrary());
    CHECK(hasProblem(fallen, "missing_asset", "roof"));
    CHECK(placementsOf(fallen, "rafter").empty());
    const BuildPart* own = raftersOf(fallen, "roof");
    const BuildPart* plain = raftersOf(bare, "roof");
    REQUIRE(own);
    REQUIRE(plain);
    CHECK(*own == *plain);
}

TEST_CASE("rafters fall back to Plynth's when their asset cannot fit", "[core][rafters][partasset]")
{
    const BuildPlan bare = makeBuildPlan(house("gable"), beamLibrary());
    Project p = house("gable");
    p.plan.roof.rafters->asset = beam("huge_beam");
    const BuildPlan fallen = makeBuildPlan(p, beamLibrary());
    CHECK(hasProblem(fallen, "part_asset_cannot_fit", "roof"));
    CHECK(placementsOf(fallen, "rafter").empty());
    const BuildPart* own = raftersOf(fallen, "roof");
    REQUIRE(own);
    CHECK(*own == *raftersOf(bare, "roof"));
}

TEST_CASE("SetExposedRaftersCommand sets, keeps the asset, refuses and undoes", "[core][rafters][command]")
{
    Project p = house("gable", false);
    ExposedRafters wide;
    wide.spacing = 0.9;
    SetExposedRaftersCommand set("roof", wide);
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.roof.rafters);
    CHECK(p.plan.roof.rafters->spacing == 0.9);
    test::requireOk(checkPlan(p.plan));

    p.plan.roof.rafters->asset = beam("beam");
    ExposedRafters deep = wide;
    deep.depth = 0.3;
    test::requireOk(SetExposedRaftersCommand("roof", deep).apply(p));
    REQUIRE(p.plan.roof.rafters->asset);
    CHECK(p.plan.roof.rafters->depth == 0.3);
    test::requireOk(SetExposedRaftersCommand("roof", deep, false).apply(p));
    CHECK_FALSE(p.plan.roof.rafters->asset);

    p.plan.floors[0].canopies.push_back(porch());
    p.plan.floors[0].canopies[0].roof.rafters.reset();
    test::requireOk(SetExposedRaftersCommand("cn1", wide).apply(p));
    CHECK(p.plan.floors[0].canopies[0].roof.rafters);

    ExposedRafters bad;
    bad.spacing = 0.05;
    CHECK(SetExposedRaftersCommand("roof", bad).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetExposedRaftersCommand("rf9", wide).apply(p).code == ErrorCode::NotFound);

    SetExposedRaftersCommand clear("roof", std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.roof.rafters);
    clear.undo(p);
    CHECK(p.plan.roof.rafters);
}

TEST_CASE("exposed rafters survive a save and a read", "[core][rafters][json]")
{
    Project p = house("gable");
    p.plan.roof.rafters->tail = 0.2;
    p.plan.roof.rafters->material = "oak_planks";
    p.plan.roof.rafters->asset = beam("beam");
    const PlanRead back = planFromJson(planToJson(p.plan));
    test::requireOk(back.status);
    CHECK(back.plan == p.plan);
}
