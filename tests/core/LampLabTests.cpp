#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ProjectJson.h>
#include <plynth/core/catalog/AssetLight.h>
#include <plynth/core/catalog/AssetMount.h>
#include <plynth/core/catalog/LampReport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

// Issue 296: the mount and bulb rules on small made up lamp parts, the lamp report, and the lamp lab sample's own
// expectations checked against those rules.

namespace {

// A piece of a material: its middle and its size in metres, in the asset's frame.
AssetPiece piece(std::array<double, 3> centre, std::array<double, 3> size)
{
    AssetPiece p;
    p.centre = centre;
    p.size = size;
    p.area = 2.0 * (size[0] * size[1] + size[1] * size[2] + size[0] * size[2]);
    return p;
}

// A light with the bulb slot Bulb and the default type, at the default place.
AssetLight bulbLight()
{
    AssetLight light;
    light.bulbSlots = {"Bulb"};
    return light;
}

// A pendant's parts: a canopy plate on top of a stem, and a round bulb at the bottom.
std::vector<AssetMaterialPieces> stemWithPlate()
{
    return {{"Bulb", {piece({0.0, 0.0, 0.04}, {0.08, 0.08, 0.08})}},
            {"Metal", {piece({0.0, 0.0, 0.885}, {0.12, 0.12, 0.03}), piece({0.0, 0.0, 0.48}, {0.01, 0.01, 0.78})}}};
}

// The sample samples.json and the lamp lab's lamps.json.
nlohmann::json readSampleFile(const std::filesystem::path& relative)
{
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_SAMPLES_DIR) / relative);
    REQUIRE_FALSE(text.empty());
    return nlohmann::json::parse(text);
}

// Three numbers of a JSON list.
std::array<double, 3> numbers(const nlohmann::json& list)
{
    return {list.at(0).get<double>(), list.at(1).get<double>(), list.at(2).get<double>()};
}

}

TEST_CASE("a round bulb on a stem with a plate gets a point light at its middle with its radius", "[catalog][lamp]")
{
    const std::vector<AssetLight> lights = lightsAtBulbs(bulbLight(), stemWithPlate(), true);
    REQUIRE(lights.size() == 1);
    CHECK(lights[0].type == "point");
    CHECK(lights[0].offset[2] == Approx(0.04));
    CHECK(lights[0].radius == Approx(0.04));
    CHECK(lights[0].length == 0.0);
    CHECK(lampLightShape(lights[0]) == "point");
}

TEST_CASE("a long thin bar gets a tube along it", "[catalog][lamp]")
{
    const AssetLight light = lightAtPiece(bulbLight(), piece({0.0, 0.0, 0.015}, {1.16, 0.03, 0.03}), true);
    CHECK(light.type == "point");
    CHECK(light.length == Approx(1.16));
    CHECK(light.radius == Approx(0.015));
    CHECK(light.facing == std::array<double, 3>{1.0, 0.0, 0.0});
    CHECK(lampLightShape(light) == "tube");
}

TEST_CASE("a flat panel under a ceiling lamp gets a rect light of its size shining down", "[catalog][lamp]")
{
    const AssetLight light = lightAtPiece(bulbLight(), piece({0.0, 0.0, 0.0025}, {0.10, 0.10, 0.005}), true);
    CHECK(light.type == "rect");
    CHECK(light.width == Approx(0.10));
    CHECK(light.height == Approx(0.10));
    CHECK(light.facing == std::array<double, 3>{0.0, 0.0, -1.0});
    CHECK(lampLightShape(light) == "rect");
}

TEST_CASE("a flat panel standing at the front of a wall plate shines out of the front", "[catalog][lamp]")
{
    const AssetLight light = lightAtPiece(bulbLight(), piece({0.0, -0.05, 0.10}, {0.12, 0.005, 0.20}), true);
    CHECK(light.type == "rect");
    CHECK(light.facing == std::array<double, 3>{0.0, -1.0, 0.0});
}

TEST_CASE("three separate bulbs get three lights that share the power", "[catalog][lamp]")
{
    AssetLight light = bulbLight();
    light.power = 30.0;
    const std::vector<AssetMaterialPieces> pieces{
        {"Bulb", {piece({-0.25, 0.0, 0.04}, {0.08, 0.08, 0.08}), piece({0.0, 0.0, 0.04}, {0.08, 0.08, 0.08}),
                  piece({0.25, 0.0, 0.04}, {0.08, 0.08, 0.08})}}};
    const std::vector<AssetLight> lights = lightsAtBulbs(light, pieces, true);
    REQUIRE(lights.size() == 3);
    std::set<double> xs;
    for (const AssetLight& one : lights) {
        CHECK(one.power == Approx(10.0));
        xs.insert(std::round(one.offset[0] * 100.0) / 100.0);
    }
    CHECK(xs == std::set<double>{-0.25, 0.0, 0.25});
}

TEST_CASE("a pendant stored upside down is turned half a turn about Y and keeps its front", "[catalog][lamp][mount]")
{
    const QuarterTurns turns = mountTurns(MountFace::Bottom, MountKind::Ceiling);
    CHECK(turns == QuarterTurns{0, 180, 0});
    CHECK(turnedFace(MountFace::Bottom, turns) == MountFace::Top);
    CHECK(turnedFace(MountFace::Front, turns) == MountFace::Front);
}

TEST_CASE("a wall lamp stored with its plate at the bottom is turned a quarter turn about X", "[catalog][lamp][mount]")
{
    const QuarterTurns turns = mountTurns(MountFace::Bottom, MountKind::Wall);
    CHECK(turns == QuarterTurns{90, 0, 0});
    CHECK(turnedFace(MountFace::Bottom, turns) == MountFace::Back);
}

TEST_CASE("lamps already the right way round need no turn", "[catalog][lamp][mount]")
{
    CHECK(mountTurns(MountFace::Top, MountKind::Ceiling) == QuarterTurns{0, 0, 0});
    CHECK(mountTurns(MountFace::Back, MountKind::Wall) == QuarterTurns{0, 0, 0});
    CHECK(mountTurns(MountFace::Bottom, MountKind::Stand) == QuarterTurns{0, 0, 0});
}

TEST_CASE("a good lamp has no problem in its report", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Top;
    mount.confidence = 0.9;
    const std::vector<AssetMaterialPieces> pieces = stemWithPlate();
    const std::vector<AssetLight> lights = lightsAtBulbs(bulbLight(), pieces, true);
    const LampReport report = lampReport("pendant", mount, lights, pieces);
    CHECK(report.problems.empty());
    REQUIRE(report.bulbs.size() == 1);
    CHECK(report.bulbs[0].centre[2] == Approx(0.04));

    const Json json = lampReportToJson(report);
    CHECK(json.at("asset") == "pendant");
    CHECK(json.at("ok") == true);
    CHECK(json.at("mount").at("face") == "top");
    REQUIRE(json.at("lights").size() == 1);
    CHECK(json.at("lights")[0].at("shape") == "point");
    CHECK(json.at("lights")[0].at("radius").get<double>() == Approx(0.04));
    CHECK(json.at("bulbs").size() == 1);
    CHECK(json.at("problems").empty());
}

TEST_CASE("the lamp report names a lamp that was never checked and has no light", "[catalog][lamp][report]")
{
    const LampReport report = lampReport("plain", std::nullopt, {}, std::nullopt);
    REQUIRE(report.problems.size() == 2);
    CHECK(report.problems[0].code == "not_checked");
    CHECK(report.problems[1].code == "no_light");
    CHECK(lampReportToJson(report).at("mount").is_null());
    CHECK(lampReportToJson(report).at("ok") == false);
}

TEST_CASE("the lamp report says which turn puts an upside down pendant right", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Bottom;
    mount.confidence = 1.0;
    mount.turns = mountTurns(MountFace::Bottom, MountKind::Ceiling);
    const LampReport report = lampReport("pendant_upside_down", mount, lightsAtBulbs(bulbLight(), stemWithPlate(), true),
                                         stemWithPlate());
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].code == "needs_turn");
    CHECK(report.problems[0].message ==
          "The lamp is fixed by its bottom, but a ceiling lamp is fixed by its top. Turn it with plynth assets orient "
          "pendant_upside_down --y 180.");
}

TEST_CASE("the lamp report keeps a turn the check is not sure of as a note, not a problem", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Right;
    mount.confidence = 0.009;
    mount.turns = mountTurns(MountFace::Right, MountKind::Ceiling);
    const LampReport report = lampReport("led_triple", mount, lightsAtBulbs(bulbLight(), stemWithPlate(), true), stemWithPlate());
    CHECK(report.problems.empty());
    REQUIRE(report.notes.size() == 1);
    CHECK(report.notes[0].code == "mount_unsure");
    CHECK(report.notes[0].message ==
          "The mount check thinks the lamp may be fixed by its right, but it is only 1% sure. If that is right, turn it "
          "with plynth assets orient led_triple --y 270.");
    const Json json = lampReportToJson(report);
    CHECK(json.at("ok") == true);
    CHECK(json.at("notes").size() == 1);
}

TEST_CASE("the lamp report names a mount check that found no face", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Wall;
    const LampReport report = lampReport("sconce", mount, lightsAtBulbs(bulbLight(), stemWithPlate(), true), stemWithPlate());
    REQUIRE(report.problems.size() == 1);
    CHECK(report.problems[0].code == "no_mount");
}

TEST_CASE("the lamp report finds a light outside its bulb and too few lights", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Top;
    const std::vector<AssetMaterialPieces> pieces{
        {"Bulb", {piece({-0.25, 0.0, 0.04}, {0.08, 0.08, 0.08}), piece({0.25, 0.0, 0.04}, {0.08, 0.08, 0.08})}}};
    AssetLight light = bulbLight();
    light.offset = {0.0, 0.0, 0.5};
    const LampReport report = lampReport("two_bulbs", mount, {light}, pieces);
    CHECK(report.bulbs.size() == 2);
    REQUIRE(report.problems.size() == 2);
    CHECK(report.problems[0].code == "light_outside_bulb");
    CHECK(report.problems[1].code == "too_few_lights");
    CHECK(report.problems[1].message == "The lamp has 2 bulbs but 1 light.");
}

TEST_CASE("the lamp report names bulbs never measured and bulb slots with no piece", "[catalog][lamp][report]")
{
    AssetMount mount;
    mount.kind = MountKind::Stand;
    mount.face = MountFace::Bottom;
    const LampReport unmeasured = lampReport("lamp", mount, {bulbLight()}, std::nullopt);
    REQUIRE(unmeasured.problems.size() == 1);
    CHECK(unmeasured.problems[0].code == "not_measured");

    const std::vector<AssetMaterialPieces> noBulb{{"Metal", {piece({0.0, 0.0, 0.5}, {0.1, 0.1, 1.0})}}};
    const LampReport empty = lampReport("lamp", mount, {bulbLight()}, noBulb);
    REQUIRE(empty.problems.size() == 1);
    CHECK(empty.problems[0].code == "no_bulb");
}

TEST_CASE("a light counts as inside its bulb within a centimetre", "[catalog][lamp][report]")
{
    const AssetPiece bulb = piece({0.0, 0.0, 0.1}, {0.04, 0.04, 0.04});
    CHECK(pointInPiece({0.0, 0.0, 0.1}, bulb));
    CHECK(pointInPiece({0.029, 0.0, 0.1}, bulb));
    CHECK_FALSE(pointInPiece({0.031, 0.0, 0.1}, bulb));
    CHECK_FALSE(pointInPiece({0.0, 0.0, 0.2}, bulb));
}

TEST_CASE("an asset is a lamp when it is in the lamp category or carries a light", "[catalog][lamp][report]")
{
    AssetInfo info;
    info.id = "thing";
    CHECK_FALSE(isLampAsset(info));
    info.categories = {"lamp"};
    CHECK(isLampAsset(info));
    info.categories = {"decor"};
    info.lights = {bulbLight()};
    CHECK(isLampAsset(info));
}

TEST_CASE("the lamp lab lists every lamp it places, each a sample lamp in the lamp category", "[catalog][lamp][samples]")
{
    const nlohmann::json samples = readSampleFile("samples.json");
    const nlohmann::json lab = readSampleFile(std::filesystem::path("projects") / "lamp-lab" / "lamps.json");
    const nlohmann::json plan = readSampleFile(std::filesystem::path("projects") / "lamp-lab" / "plan.json");
    CHECK(lab.at("format") == "plynth-lamp-lab");
    CHECK(lab.at("version") == 1);

    std::set<std::string> placed;
    for (const auto& item : plan.at("floors").at(0).at("items")) placed.insert(item.at("id").get<std::string>());
    std::set<std::string> sampleLamps;
    for (const auto& asset : samples.at("assets")) {
        const auto& categories = asset.at("categories");
        if (std::find(categories.begin(), categories.end(), "lamp") != categories.end()) {
            sampleLamps.insert(asset.at("id").get<std::string>());
        }
    }
    REQUIRE(lab.at("lamps").size() >= 10);
    for (const auto& lamp : lab.at("lamps")) {
        INFO(lamp.at("item").get<std::string>());
        CHECK(placed.count(lamp.at("item").get<std::string>()) == 1);
        CHECK(sampleLamps.count(lamp.at("asset").get<std::string>()) == 1);
    }
}

TEST_CASE("the words of each sample lamp give the mount kind the lamp lab expects", "[catalog][lamp][samples][mount]")
{
    const nlohmann::json samples = readSampleFile("samples.json");
    const nlohmann::json lab = readSampleFile(std::filesystem::path("projects") / "lamp-lab" / "lamps.json");
    for (const auto& lamp : lab.at("lamps")) {
        const std::string id = lamp.at("asset").get<std::string>();
        INFO(id);
        bool found = false;
        for (const auto& asset : samples.at("assets")) {
            if (asset.at("id") != id) continue;
            found = true;
            const MountKind kind = mountKindFromWords("", asset.at("categories").get<std::vector<std::string>>(),
                                                      asset.at("tags").get<std::vector<std::string>>(),
                                                      asset.at("name").get<std::string>());
            CHECK(std::string(mountKindName(kind)) == lamp.at("kind").get<std::string>());
            const std::optional<MountFace> stored = mountFaceFromName(lamp.at("stored_face").get<std::string>());
            REQUIRE(stored.has_value());
            CHECK(turnedFace(*stored, mountTurns(*stored, kind)) == expectedMountFace(kind));
        }
        CHECK(found);
    }
}

TEST_CASE("the bulb rules give each lamp lab lamp the light and the number of lights it expects", "[catalog][lamp][samples]")
{
    const nlohmann::json lab = readSampleFile(std::filesystem::path("projects") / "lamp-lab" / "lamps.json");
    for (const auto& lamp : lab.at("lamps")) {
        INFO(lamp.at("asset").get<std::string>());
        AssetMaterialPieces bulbs;
        bulbs.material = "Bulb";
        for (const auto& bulb : lamp.at("asset_bulbs")) bulbs.pieces.push_back(piece(numbers(bulb.at("centre")), numbers(bulb.at("size"))));
        const std::vector<AssetMaterialPieces> pieces{bulbs};
        const std::vector<AssetLight> lights = lightsAtBulbs(bulbLight(), pieces, true);
        CHECK(lights.size() == lamp.at("asset_bulbs").size());
        CHECK(lights.size() == lamp.at("bulbs").size());
        for (const AssetLight& light : lights) {
            CHECK(lampLightShape(light) == lamp.at("light").get<std::string>());
        }
        AssetMount mount;
        mount.kind = *mountKindFromName(lamp.at("kind").get<std::string>());
        mount.face = expectedMountFace(mount.kind);
        const LampReport report = lampReport(lamp.at("asset").get<std::string>(), mount, lights, pieces);
        CHECK(report.problems.empty());
    }
}

TEST_CASE("the lamp lab plan reads and places every wall lamp on a wall and every ceiling lamp on the ceiling", "[catalog][lamp][samples]")
{
    const nlohmann::json lab = readSampleFile(std::filesystem::path("projects") / "lamp-lab" / "lamps.json");
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects" / "lamp-lab" / "plan.json");
    const PlanRead read = planFromJson(Json::parse(text));
    test::requireOk(read.status);
    REQUIRE(read.plan.floors.size() == 1);
    const Floor& floor = read.plan.floors[0];
    for (const auto& lamp : lab.at("lamps")) {
        const std::string id = lamp.at("item").get<std::string>();
        INFO(id);
        const auto item = std::find_if(floor.items.begin(), floor.items.end(), [&](const Item& i) { return i.id == id; });
        REQUIRE(item != floor.items.end());
        const std::string placed = lamp.at("placed").get<std::string>();
        CHECK(item->onCeiling == (placed == "ceiling"));
        CHECK(item->wall.has_value() == (placed == "wall"));
    }
}
