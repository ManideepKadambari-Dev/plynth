#include "OlderFormats.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Lighting.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <string>

using namespace plynth;
using Catch::Matchers::WithinAbs;
using plynth::test::schemaProblem;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// Lighting with every field away from its default.
Lighting everyFieldLighting()
{
    Lighting l;
    l.sun.enabled = false;
    l.sun.mode = SunMode::Direction;
    l.sun.time = 9.5;
    l.sun.latitude = -33.0;
    l.sun.north = 90.0;
    l.sun.azimuth = 135.0;
    l.sun.elevation = 55.0;
    l.sun.strength = 2.5;
    l.sky.enabled = false;
    l.sky.strength = 0.4;
    return l;
}

// Checks changed lighting, giving the status of checkLighting.
Status checkChanged(const std::function<void(Lighting&)>& change)
{
    Lighting l;
    change(l);
    return checkLighting(l);
}

// The sun at a time and latitude in time mode.
SunPosition at(double time, double latitude)
{
    SunSettings sun;
    sun.time = time;
    sun.latitude = latitude;
    return sunPosition(sun);
}

}

TEST_CASE("the default lighting is valid and matches the contract", "[core][lighting]")
{
    const Lighting l;
    CHECK(checkLighting(l).ok());
    CHECK(l.sun.enabled);
    CHECK(l.sun.mode == SunMode::Time);
    CHECK(l.sun.time == 15.0);
    CHECK(l.sun.latitude == 45.0);
    CHECK(l.sun.north == 0.0);
    CHECK(l.sun.azimuth == 225.0);
    CHECK(l.sun.elevation == 40.0);
    CHECK(l.sun.strength == 1.0);
    CHECK(l.sky.enabled);
    CHECK(l.sky.strength == 1.0);
    CHECK(everyFieldLighting() != l);
}

TEST_CASE("every lighting rule refuses", "[core][lighting]")
{
    CHECK(checkChanged([](Lighting&) {}).ok());

    CHECK(checkChanged([](Lighting& l) { l.sun.time = 0.0; l.sun.mode = SunMode::Direction; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.time = 24.0; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.time = -0.5; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.time = kNaN; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.time = 23.9; l.sun.mode = SunMode::Direction; }).ok());

    CHECK(checkChanged([](Lighting& l) { l.sun.latitude = 66.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.latitude = -66.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.latitude = 66.5; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.latitude = -66.5; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.latitude = kInf; }).code == ErrorCode::InvalidValue);

    CHECK(checkChanged([](Lighting& l) { l.sun.north = 359.9; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.north = 360.0; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.north = -1.0; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.north = kNaN; }).code == ErrorCode::InvalidValue);

    CHECK(checkChanged([](Lighting& l) { l.sun.azimuth = 360.0; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.azimuth = -0.1; }).code == ErrorCode::InvalidValue);

    CHECK(checkChanged([](Lighting& l) { l.sun.elevation = 2.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.elevation = 90.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.elevation = 1.9; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.elevation = 90.1; }).code == ErrorCode::InvalidValue);

    CHECK(checkChanged([](Lighting& l) { l.sun.strength = 0.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.strength = 10.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.strength = 10.1; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sun.strength = -0.1; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sky.strength = 0.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sky.strength = 10.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sky.strength = 10.1; }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Lighting& l) { l.sky.strength = kNaN; }).code == ErrorCode::InvalidValue);
}

TEST_CASE("a sun below the horizon is refused in time mode only", "[core][lighting]")
{
    const Status night = checkChanged([](Lighting& l) { l.sun.time = 5.0; l.sun.latitude = 60.0; });
    CHECK(night.code == ErrorCode::InvalidValue);
    CHECK(night.message == "The sun is below the horizon at 5.0 h.");
    CHECK(night.where == "/lighting/sun/time");

    CHECK_FALSE(checkChanged([](Lighting& l) { l.sun.time = 0.0; }).ok());
    CHECK_FALSE(checkChanged([](Lighting& l) { l.sun.time = 23.5; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.time = 12.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.time = 8.0; l.sun.latitude = 0.0; }).ok());
    CHECK_FALSE(checkChanged([](Lighting& l) { l.sun.time = 5.0; l.sun.latitude = 0.0; }).ok());
    CHECK(checkChanged([](Lighting& l) { l.sun.time = 5.0; l.sun.latitude = 60.0; l.sun.mode = SunMode::Direction; }).ok());
}

TEST_CASE("the sun position follows the equinox model", "[core][lighting]")
{
    auto expect = [](const SunPosition& p, double azimuth, double elevation) {
        CHECK_THAT(p.azimuth, WithinAbs(azimuth, 1e-6));
        CHECK_THAT(p.elevation, WithinAbs(elevation, 1e-6));
    };
    expect(at(12.0, 45.0), 180.0, 45.0);
    expect(at(12.0, -33.0), 0.0, 57.0);
    expect(at(12.0, 0.0), 0.0, 90.0);
    expect(at(6.0, 0.0), 90.0, 0.0);
    expect(at(18.0, 0.0), 270.0, 0.0);
    expect(at(6.0, 45.0), 90.0, 0.0);
    expect(at(18.0, -33.0), 270.0, 0.0);

    const SunPosition morning = at(9.0, 45.0);
    CHECK(morning.azimuth > 90.0);
    CHECK(morning.azimuth < 180.0);
    CHECK_THAT(morning.elevation, WithinAbs(std::asin(std::cos(45.0 * kPi / 180.0) * std::cos(-45.0 * kPi / 180.0)) * 180.0 / kPi, 1e-9));
    const SunPosition afternoon = at(15.0, 45.0);
    CHECK_THAT(afternoon.elevation, WithinAbs(morning.elevation, 1e-9));
    CHECK_THAT(afternoon.azimuth, WithinAbs(360.0 - morning.azimuth, 1e-9));

    const SunPosition southMorning = at(9.0, -33.0);
    CHECK(southMorning.azimuth > 0.0);
    CHECK(southMorning.azimuth < 90.0);

    for (const double latitude : {45.0, 0.0, -33.0}) {
        for (const double time : {6.0, 9.0, 12.0, 15.0, 18.0}) {
            const SunPosition p = at(time, latitude);
            CHECK(p.azimuth >= 0.0);
            CHECK(p.azimuth < 360.0);
            CHECK(p.elevation > -1e-9);
            CHECK(p.elevation <= 90.0);
        }
    }
    CHECK(at(12.0, 0.0) == at(12.0, 0.0));
}

TEST_CASE("direction mode gives the azimuth and elevation as set", "[core][lighting]")
{
    SunSettings sun;
    sun.mode = SunMode::Direction;
    sun.azimuth = 123.0;
    sun.elevation = 33.0;
    sun.time = 3.0;
    sun.north = 200.0;
    CHECK(sunPosition(sun) == SunPosition{123.0, 33.0});
}

TEST_CASE("sun mode names", "[core][lighting]")
{
    CHECK(sunModeName(SunMode::Time) == "time");
    CHECK(sunModeName(SunMode::Direction) == "direction");
    CHECK(*sunModeFromName("time") == SunMode::Time);
    CHECK(*sunModeFromName("direction") == SunMode::Direction);
    CHECK_FALSE(sunModeFromName("Time"));
    CHECK_FALSE(sunModeFromName(""));
}

TEST_CASE("lighting round trips through project.json and matches the schema", "[core][json][lighting]")
{
    ProjectSettings settings;
    settings.name = "Sunny";
    settings.lighting = everyFieldLighting();
    const Json json = settingsToJson(settings);
    CHECK(json["version"] == 9);
    CHECK(json["lighting"]["sun"]["mode"] == "direction");
    CHECK(json["lighting"]["sun"]["time"] == 9.5);
    CHECK(json["lighting"]["sky"]["enabled"] == false);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");
    CHECK(schemaProblem("project.v7.schema.json", plain(json)) != "");

    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings == settings);
    CHECK_FALSE(read.migrated);
    CHECK(settingsToJson(read.settings) == json);

    ProjectSettings defaults;
    defaults.name = "Plain";
    const Json plainJson = settingsToJson(defaults);
    CHECK(plainJson["lighting"]["sun"]["time"] == 15.0);
    CHECK(plainJson["lighting"]["sun"]["mode"] == "time");
    CHECK(plainJson["lighting"]["sky"]["strength"] == 1.0);
    CHECK(schemaProblem("project.schema.json", plain(plainJson)) == "");
}

TEST_CASE("a version 7 project opens at 8 with the default lighting", "[core][json][lighting][migrate]")
{
    ProjectSettings settings;
    settings.name = "Old";
    Json json = settingsToJson(settings);
    test::projectBackTo7(json);
    CHECK(schemaProblem("project.v7.schema.json", plain(json)) == "");
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 7);
    CHECK(read.migrated);
    CHECK(read.settings.lighting == Lighting{});
    CHECK(settingsToJson(read.settings)["version"] == 9);

    Json newer = settingsToJson(settings);
    newer["version"] = 10;
    CHECK(settingsFromJson(newer).status.code == ErrorCode::UnsupportedVersion);
}

TEST_CASE("missing lighting fields keep their defaults and bad ones are refused", "[core][json][lighting]")
{
    ProjectSettings settings;
    settings.name = "Partial";
    const Json good = settingsToJson(settings);
    auto read = [&](const std::function<void(Json&)>& change) {
        Json json = good;
        change(json);
        return settingsFromJson(json);
    };

    const SettingsRead partial = read([](Json& j) {
        j["lighting"] = Json{{"sun", Json{{"time", 12.0}}}};
    });
    test::requireOk(partial.status);
    CHECK(partial.settings.lighting.sun.time == 12.0);
    CHECK(partial.settings.lighting.sun.latitude == 45.0);
    CHECK(partial.settings.lighting.sky == SkySettings{});

    CHECK(read([](Json& j) { j["lighting"]["sun"]["mode"] = "noon"; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sun"]["time"] = "noon"; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sun"]["time"] = 24.0; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sun"]["time"] = 5.0; j["lighting"]["sun"]["latitude"] = 60.0; }).status.code ==
          ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sun"]["strength"] = 11.0; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sun"]["extra"] = 1; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["sky"]["enabled"] = 1; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"]["fog"] = Json::object(); }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["lighting"] = 3; }).status.code == ErrorCode::BadFile);
}

TEST_CASE("the project schema refuses bad lighting", "[core][json][lighting]")
{
    ProjectSettings settings;
    settings.name = "Schema";
    const Json good = settingsToJson(settings);
    auto problem = [&](const std::function<void(Json&)>& change) {
        Json json = good;
        change(json);
        return schemaProblem("project.schema.json", plain(json));
    };
    CHECK(problem([](Json&) {}) == "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["mode"] = "noon"; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["time"] = 24; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["latitude"] = 70; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["north"] = 360; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["elevation"] = 1; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sun"]["strength"] = 11; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sky"]["strength"] = -1; }) != "");
    CHECK(problem([](Json& j) { j["lighting"]["sky"]["extra"] = true; }) != "");
}
