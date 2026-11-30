#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/Lighting.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Render.h>
#include <plynth/core/commands/LightingCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;
namespace fs = std::filesystem;

namespace {

constexpr double kPi = 3.14159265358979323846;

// Time mode lighting at a time, latitude and north.
Lighting timeLighting(double time, double latitude, double north)
{
    Lighting l;
    l.sun.time = time;
    l.sun.latitude = latitude;
    l.sun.north = north;
    return l;
}

// Checks that a direction is a unit vector.
void requireUnit(const std::array<double, 3>& d)
{
    CHECK_THAT(d[0] * d[0] + d[1] * d[1] + d[2] * d[2], WithinAbs(1.0, 1e-9));
}

// The job of a project with these lighting settings, checked against the job schema.
Json jobWith(const Lighting& lighting)
{
    Project p = buildProject();
    p.settings.lighting = lighting;
    const BuildPlan plan = makeBuildPlan(p, {});
    const Json job = makeBuildJob(p, plan, BuildSettings{}, "D:/Projects/Flat", "job-1", "D:/Projects/Flat/build/result.json");
    INFO(job.dump().substr(0, 200));
    CHECK(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())) == "");
    return job;
}

}

TEST_CASE("the sun direction follows time, latitude and north", "[core][lighting]")
{
    for (const double latitude : {45.0, 0.0, -33.0}) {
        for (const double north : {0.0, 90.0}) {
            for (const double time : {6.0, 9.0, 12.0, 15.0, 18.0}) {
                Lighting l = timeLighting(time, latitude, north);
                if (!checkLighting(l).ok()) {
                    // At the horizon: the time model is refused, so use the same place in direction mode.
                    l.sun.mode = SunMode::Direction;
                    l.sun.elevation = kMinSunElevation;
                    l.sun.azimuth = time < 12.0 ? 90.0 : 270.0;
                }
                const ResolvedLighting r = resolveLighting(l);
                INFO("time " << time << " latitude " << latitude << " north " << north);
                requireUnit(r.direction);
                const double az = (r.position.azimuth + north) * kPi / 180.0;
                const double el = r.position.elevation * kPi / 180.0;
                CHECK_THAT(r.direction[0], WithinAbs(-std::sin(az) * std::cos(el), 1e-9));
                CHECK_THAT(r.direction[1], WithinAbs(-std::cos(az) * std::cos(el), 1e-9));
                CHECK_THAT(r.direction[2], WithinAbs(-std::sin(el), 1e-9));
                CHECK(r.direction[2] < 0.0);
            }
        }
    }
}

TEST_CASE("noon at latitude 45 with north up the plan shines from the south", "[core][lighting]")
{
    const ResolvedLighting r = resolveLighting(timeLighting(12.0, 45.0, 0.0));
    CHECK_THAT(r.position.azimuth, WithinAbs(180.0, 1e-9));
    CHECK_THAT(r.position.elevation, WithinAbs(45.0, 1e-9));
    CHECK_THAT(r.direction[0], WithinAbs(0.0, 1e-9));
    CHECK_THAT(r.direction[1], WithinAbs(std::cos(45.0 * kPi / 180.0), 1e-9));
    CHECK_THAT(r.direction[2], WithinAbs(-std::sin(45.0 * kPi / 180.0), 1e-9));
    // North turned a quarter clockwise: the sun's bearing on the plan moves with it.
    const ResolvedLighting turned = resolveLighting(timeLighting(12.0, 45.0, 90.0));
    CHECK_THAT(turned.direction[0], WithinAbs(std::cos(45.0 * kPi / 180.0), 1e-9));
    CHECK_THAT(turned.direction[1], WithinAbs(0.0, 1e-9));
}

TEST_CASE("morning sun comes from the east and afternoon from the west", "[core][lighting]")
{
    const ResolvedLighting morning = resolveLighting(timeLighting(9.0, 45.0, 0.0));
    const ResolvedLighting afternoon = resolveLighting(timeLighting(15.0, 45.0, 0.0));
    CHECK(morning.direction[0] < 0.0);
    CHECK(afternoon.direction[0] > 0.0);
    CHECK_THAT(morning.direction[0], WithinAbs(-afternoon.direction[0], 1e-9));
    CHECK_THAT(morning.direction[1], WithinAbs(afternoon.direction[1], 1e-9));
}

TEST_CASE("direction mode gives the fixture directions", "[core][lighting]")
{
    Lighting l;
    l.sun.mode = SunMode::Direction;
    l.sun.azimuth = 100.0;
    l.sun.elevation = 35.0;
    const ResolvedLighting r = resolveLighting(l);
    CHECK_THAT(r.direction[0], WithinAbs(-0.806707, 1e-6));
    CHECK_THAT(r.direction[1], WithinAbs(0.142244, 1e-6));
    CHECK_THAT(r.direction[2], WithinAbs(-0.573576, 1e-6));
    l.sun.azimuth = 260.0;
    l.sun.elevation = 25.0;
    const ResolvedLighting r2 = resolveLighting(l);
    CHECK_THAT(r2.direction[0], WithinAbs(0.892539, 1e-6));
    CHECK_THAT(r2.direction[1], WithinAbs(0.157379, 1e-6));
    CHECK_THAT(r2.direction[2], WithinAbs(-0.422618, 1e-6));
    l.sun.elevation = 90.0;
    const ResolvedLighting down = resolveLighting(l);
    CHECK_THAT(down.direction[0], WithinAbs(0.0, 1e-9));
    CHECK_THAT(down.direction[1], WithinAbs(0.0, 1e-9));
    CHECK_THAT(down.direction[2], WithinAbs(-1.0, 1e-9));
}

TEST_CASE("sun and sky switches and strengths resolve", "[core][lighting]")
{
    Lighting l;
    ResolvedLighting r = resolveLighting(l);
    CHECK(r.sun);
    CHECK(r.sky);
    CHECK(r.sunEnergy == kSunEnergy);
    CHECK(r.skyStrength == 1.0);

    l.sun.strength = 2.5;
    l.sky.strength = 0.4;
    r = resolveLighting(l);
    CHECK_THAT(r.sunEnergy, WithinAbs(kSunEnergy * 2.5, 1e-12));
    CHECK(r.skyStrength == 0.4);

    l.sun.strength = 0.0;
    CHECK_FALSE(resolveLighting(l).sun);
    l.sun.strength = 1.0;
    l.sun.enabled = false;
    CHECK_FALSE(resolveLighting(l).sun);
    l.sky.enabled = false;
    CHECK_FALSE(resolveLighting(l).sky);
    l.sky.enabled = true;
    l.sky.strength = 0.0;
    CHECK_FALSE(resolveLighting(l).sky);
}

TEST_CASE("SetLightingCommand applies, undoes, redoes and refuses bad values", "[core][lighting][commands]")
{
    Project p = buildProject();
    const Project before = p;
    Lighting l = timeLighting(9.0, 0.0, 90.0);
    l.sky.strength = 0.5;
    SetLightingCommand set(l);
    CHECK(set.changes() == Change::Settings);
    requireOk(set.apply(p));
    CHECK(p.settings.lighting == l);
    set.undo(p);
    CHECK(p == before);
    requireOk(set.apply(p));
    CHECK(p.settings.lighting == l);

    Project q = before;
    SetLightingCommand night(timeLighting(5.0, 60.0, 0.0));
    CHECK(night.apply(q).code == ErrorCode::InvalidValue);
    CHECK(q == before);
    Lighting bad;
    bad.sky.strength = 11.0;
    SetLightingCommand tooStrong(bad);
    CHECK(tooStrong.apply(q).code == ErrorCode::InvalidValue);
    CHECK(q == before);
}

TEST_CASE("changes with the same key merge into one undo step", "[core][lighting][commands]")
{
    Project p = buildProject();
    const Project before = p;
    CommandStack stack;
    bool merged = false;
    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(9.0, 45.0, 0.0), 7), p, &merged));
    CHECK_FALSE(merged);
    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(10.0, 45.0, 0.0), 7), p, &merged));
    CHECK(merged);
    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(11.0, 45.0, 0.0), 7), p, &merged));
    CHECK(merged);
    CHECK(p.settings.lighting.sun.time == 11.0);
    stack.undo(p);
    CHECK(p == before);

    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(9.0, 45.0, 0.0), 0), p, &merged));
    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(10.0, 45.0, 0.0), 0), p, &merged));
    CHECK_FALSE(merged);
    requireOk(stack.push(std::make_unique<SetLightingCommand>(timeLighting(12.0, 45.0, 0.0), 8), p, &merged));
    CHECK_FALSE(merged);
    stack.undo(p);
    CHECK(p.settings.lighting.sun.time == 10.0);
}

TEST_CASE("the build job carries the project's lighting", "[core][lighting][job]")
{
    const Json job = jobWith(Lighting{});
    const Json& lighting = job.at("params").at("lighting");
    REQUIRE(lighting.at("sun").is_object());
    const ResolvedLighting r = resolveLighting(Lighting{});
    CHECK_THAT(lighting.at("sun").at("direction")[0].get<double>(), WithinAbs(r.direction[0], 1e-6));
    CHECK_THAT(lighting.at("sun").at("direction")[1].get<double>(), WithinAbs(r.direction[1], 1e-6));
    CHECK_THAT(lighting.at("sun").at("direction")[2].get<double>(), WithinAbs(r.direction[2], 1e-6));
    CHECK_THAT(lighting.at("sun").at("energy").get<double>(), WithinAbs(kSunEnergy, 1e-9));
    CHECK_THAT(lighting.at("sun").at("azimuth").get<double>(), WithinAbs(r.position.azimuth, 1e-6));
    CHECK_THAT(lighting.at("sun").at("elevation").get<double>(), WithinAbs(r.position.elevation, 1e-6));
    CHECK(lighting.at("sky").at("strength") == 1.0);
    CHECK(lighting.at("sky").at("top_colour").size() == 3);
    CHECK(lighting.at("sky").at("horizon_colour").size() == 3);
}

TEST_CASE("the build job leaves out a sun or sky that is off", "[core][lighting][job]")
{
    Lighting off;
    off.sun.enabled = false;
    off.sky.enabled = false;
    const Json both = jobWith(off).at("params").at("lighting");
    CHECK(both.at("sun").is_null());
    CHECK(both.at("sky").is_null());

    Lighting noSun;
    noSun.sun.strength = 0.0;
    const Json a = jobWith(noSun).at("params").at("lighting");
    CHECK(a.at("sun").is_null());
    CHECK(a.at("sky").is_object());

    Lighting noSky;
    noSky.sky.strength = 0.0;
    const Json b = jobWith(noSky).at("params").at("lighting");
    CHECK(b.at("sun").is_object());
    CHECK(b.at("sky").is_null());
}

TEST_CASE("lighting is part of the project settings the build fingerprint covers", "[core][lighting]")
{
    Project p = buildProject();
    const std::string before = planFingerprint(p);
    p.settings.lighting = timeLighting(9.0, 0.0, 90.0);
    CHECK(planFingerprint(p) != before);
}

TEST_CASE("a render takes the project's sun, or its own", "[core][lighting][render]")
{
    TempDir tmp("render-lighting");
    const fs::path folder = tmp.path() / "Haus";
    Project project = squareProjectWithWalls();
    requireOk(saveProject(project, folder, {}));
    fs::create_directories(folder / "build");
    Json built = Json::object();
    built["plan_fingerprint"] = planFingerprint(project);
    built["plan"] = planToJson(project.plan);
    std::ofstream(folder / "build" / "built-plan.json", std::ios::binary) << built.dump(2);
    std::ofstream(folder / "build" / "building.fbx", std::ios::binary) << "FBX";

    RenderOptions options;
    options.width = 320;
    options.height = 200;
    RenderPlan plan = prepareRender(folder, project, options);
    requireOk(plan.status);
    CHECK(plan.lighting == resolveLighting(project.settings.lighting));

    project.settings.lighting = timeLighting(9.0, 45.0, 0.0);
    plan = prepareRender(folder, project, options);
    requireOk(plan.status);
    CHECK(plan.lighting == resolveLighting(project.settings.lighting));

    Lighting own = timeLighting(17.0, 0.0, 90.0);
    own.sun.strength = 0.0;
    options.lighting = own;
    plan = prepareRender(folder, project, options);
    requireOk(plan.status);
    CHECK(plan.lighting == resolveLighting(own));
    CHECK_FALSE(plan.lighting.sun);
    CHECK(plan.options.lighting == own);

    options.lighting = timeLighting(2.0, 45.0, 0.0);
    CHECK(prepareRender(folder, project, options).status.code == ErrorCode::InvalidValue);
    Lighting tooStrong;
    tooStrong.sky.strength = 99.0;
    options.lighting = tooStrong;
    CHECK(prepareRender(folder, project, options).status.code == ErrorCode::InvalidValue);

    options.lighting = timeLighting(12.0, 45.0, 0.0);
    const SceneRenderer draw = [](const RenderShot& shot, std::stop_token) {
        std::ofstream out(shot.temporaryPng, std::ios::binary);
        const unsigned char head[24] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13,
                                        0x49, 0x48, 0x44, 0x52, 0, 0, 1, 0x40, 0, 0, 0, 0xC8};
        out.write(reinterpret_cast<const char*>(head), sizeof head);
        return Status{};
    };
    const RenderReport report = renderBuilding(folder, project, options, draw);
    requireOk(report.status);
    CHECK(report.lighting == resolveLighting(*options.lighting));
    const Json json = renderReportToJson(report);
    CHECK_THAT(json.at("sun").at("azimuth").get<double>(), WithinAbs(180.0, 1e-6));
    CHECK_THAT(json.at("sun").at("elevation").get<double>(), WithinAbs(45.0, 1e-6));

    Lighting off;
    off.sun.enabled = false;
    options.lighting = off;
    CHECK(renderReportToJson(renderBuilding(folder, project, options, draw)).at("sun").is_null());
}
