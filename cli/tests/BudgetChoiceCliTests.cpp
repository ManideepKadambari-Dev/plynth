#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Clears the settings file when a test starts and when it ends.
struct ChoiceSettingsReset {
    ChoiceSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~ChoiceSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// The project's budget as saved in project.json.
nlohmann::json savedBudget(const Sample& sample) {
    const nlohmann::json project = nlohmann::json::parse(readFile(sample.folder / "project.json"));
    return project.at("budget");
}

}

TEST_CASE("the budget choices are off by default and write nothing to project.json", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-default");
    sample.drawRoomSquare();
    const auto shown = sample.run({"budget", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "budget show");
    const auto& result = shown.answer.at("result");
    CHECK(result.at("part_textures").at("sizes").empty());
    CHECK(result.at("part_textures").at("streaming") == false);
    CHECK(result.at("light_budget").at("enabled") == false);
    CHECK(result.at("light_budget").at("shadow_lights_per_room").is_null());
    CHECK(result.at("cull").at("enabled") == false);
    CHECK(result.at("cull").at("classes").size() == 3);
    CHECK(result.at("cull").at("classes").at(0).at("name") == "tiny");
    CHECK(result.at("far_proxy").at("enabled") == false);
    CHECK(result.at("far_proxy").at("unreal_sends") == true);
    CHECK(result.at("far_proxy").at("chosen") == false);
    CHECK(result.at("far_proxy").at("texture_size") == 1024);
    CHECK(result.at("last_export").is_null());
    for (const char* key : {"part_textures", "light_budget", "cull", "far_proxy"}) {
        CHECK_FALSE(savedBudget(sample).contains(key));
    }
}

TEST_CASE("budget parts sets sizes by kind, hero materials and streaming", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-parts");
    sample.drawRoomSquare();
    const std::string plan = readFile(sample.folder / "plan.json");

    const auto set = sample.run({"budget", "parts", "--size", "item=1024", "--size", "stair=512", "--hero", "brick_red",
                                 "--streaming", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "budget parts");
    const auto& parts = set.answer.at("result").at("part_textures");
    CHECK(parts.at("sizes").at("item") == 1024);
    CHECK(parts.at("sizes").at("stair") == 512);
    CHECK(parts.at("hero_materials").at(0) == "brick_red");
    CHECK(parts.at("streaming") == true);
    CHECK(set.answer.at("result").at("is_default") == false);
    CHECK(set.answer.at("result").at("previous").at("sizes").empty());
    CHECK(savedBudget(sample).at("part_textures").at("sizes").at("item") == 1024);
    CHECK(readFile(sample.folder / "plan.json") == plan);

    const auto shown = sample.run({"budget", "parts"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("part_textures") == parts);

    const auto changed = sample.run({"budget", "parts", "--clear", "stair", "--unhero", "brick_red", "--size", "door=256"});
    REQUIRE(changed.exitCode == kExitOk);
    const auto& after = changed.answer.at("result").at("part_textures");
    CHECK_FALSE(after.at("sizes").contains("stair"));
    CHECK(after.at("sizes").at("door") == 256);
    CHECK(after.at("hero_materials").empty());
    CHECK(after.at("streaming") == true);

    const auto reset1 = sample.run({"budget", "parts", "--reset"});
    REQUIRE(reset1.exitCode == kExitOk);
    CHECK(reset1.answer.at("result").at("is_default") == true);
    CHECK_FALSE(savedBudget(sample).contains("part_textures"));
}

TEST_CASE("budget parts refuses a bad kind, size or switch and saves nothing", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-parts-bad");
    sample.drawRoomSquare();
    const auto kind = sample.run({"budget", "parts", "--size", "lamp=512"});
    CHECK(kind.exitCode == kExitFailed);
    CHECK(errorCode(kind) == "invalid_value");
    const auto size = sample.run({"budget", "parts", "--size", "item=1000"});
    CHECK(size.exitCode == kExitFailed);
    CHECK(errorCode(size) == "invalid_value");
    const auto shape = sample.run({"budget", "parts", "--size", "item"});
    CHECK(shape.exitCode == kExitFailed);
    CHECK(errorCode(shape) == "invalid_value");
    const auto text = sample.run({"budget", "parts", "--size", "item=big"});
    CHECK(text.exitCode == kExitFailed);
    CHECK(sample.run({"budget", "parts", "--streaming", "maybe"}).exitCode == kExitBadArguments);
    CHECK_FALSE(savedBudget(sample).contains("part_textures"));
}

TEST_CASE("budget lights sets the project defaults and budget light sets one light's choice", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-lights");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"light", "add", "--x", "3", "--y", "5"}).exitCode == kExitOk);

    const auto set = sample.run({"budget", "lights", "--enabled", "on", "--shadows", "off", "--room-shadow-limit", "2"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "budget lights");
    const auto& lights = set.answer.at("result").at("light_budget");
    CHECK(lights.at("enabled") == true);
    CHECK(lights.at("shadows") == false);
    CHECK(lights.at("fit_range") == true);
    CHECK(lights.at("shadow_lights_per_room") == 2);
    CHECK(savedBudget(sample).at("light_budget").at("shadow_lights_per_room") == 2);

    const auto own = sample.run({"budget", "light", "l1", "--shadow", "on", "--range", "6.5"});
    REQUIRE(own.exitCode == kExitOk);
    CHECK(own.answer.at("command") == "budget light");
    CHECK(own.answer.at("result").at("light").at("id") == "l1");
    CHECK(own.answer.at("result").at("light").at("shadow") == true);
    CHECK_THAT(own.answer.at("result").at("light").at("range").get<double>(), WithinAbs(6.5, 1e-9));
    CHECK(own.answer.at("result").at("budget_on") == true);
    CHECK(savedBudget(sample).at("light_budget").at("lights").at("l1").at("shadow") == true);

    const auto shown = sample.run({"budget", "light", "l1"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("light").at("shadow") == true);

    const auto back = sample.run({"budget", "light", "l1", "--shadow", "default", "--range", "default"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("light").at("shadow").is_null());
    CHECK_FALSE(savedBudget(sample).at("light_budget").contains("lights"));

    const auto none = sample.run({"budget", "lights", "--room-shadow-limit", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("light_budget").at("shadow_lights_per_room").is_null());
    const auto off = sample.run({"budget", "lights", "--reset"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("is_default") == true);
    CHECK_FALSE(savedBudget(sample).contains("light_budget"));
}

TEST_CASE("budget light refuses an id that is no light and a range out of bounds", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-light-bad");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"light", "add", "--x", "3", "--y", "5"}).exitCode == kExitOk);
    const auto missing = sample.run({"budget", "light", "zz9", "--shadow", "off"});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
    const auto wall = sample.run({"budget", "light", "w1", "--shadow", "off"});
    CHECK(wall.exitCode == kExitFailed);
    const auto range = sample.run({"budget", "light", "l1", "--range", "0.1"});
    CHECK(range.exitCode == kExitFailed);
    CHECK(errorCode(range) == "invalid_value");
    CHECK(sample.run({"budget", "light", "l1", "--range", "far"}).exitCode == kExitFailed);
    CHECK(sample.run({"budget", "light", "l1", "--shadow", "maybe"}).exitCode == kExitBadArguments);
    CHECK_FALSE(savedBudget(sample).contains("light_budget"));
}

TEST_CASE("a light choice made while the budget is off warns that it has no effect yet", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-light-warn");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"light", "add", "--x", "3", "--y", "5"}).exitCode == kExitOk);
    const auto own = sample.run({"budget", "light", "l1", "--shadow", "off"});
    REQUIRE(own.exitCode == kExitOk);
    REQUIRE(own.answer.contains("warnings"));
    CHECK(own.answer.at("warnings").at(0).at("code") == "budget_off");
}

TEST_CASE("budget light sets a light's role and real light, which count without the budget", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-light-role");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"light-strip", "add", "--kind", "cove", "--points", "1.2,3.2,4.8,3.2"}).exitCode == kExitOk);

    const auto real = sample.run({"budget", "light", "ls1", "--real-light", "on"});
    REQUIRE(real.exitCode == kExitOk);
    CHECK(real.answer.at("result").at("light").at("real_light") == true);
    CHECK(real.answer.at("result").at("light").at("role").is_null());
    CHECK_FALSE(real.answer.contains("warnings"));
    CHECK(savedBudget(sample).at("light_budget").at("lights").at("ls1").at("real_light") == true);
    CHECK(savedBudget(sample).at("light_budget").at("enabled") == false);

    const auto role = sample.run({"budget", "light", "ls1", "--role", "main", "--real-light", "default"});
    REQUIRE(role.exitCode == kExitOk);
    CHECK(role.answer.at("result").at("light").at("role") == "main");
    CHECK(role.answer.at("result").at("light").at("real_light").is_null());
    CHECK(savedBudget(sample).at("light_budget").at("lights").at("ls1").at("role") == "main");
    CHECK_FALSE(savedBudget(sample).at("light_budget").at("lights").at("ls1").contains("real_light"));

    const auto shown = sample.run({"budget", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("light_budget").at("lights").at("ls1").at("role") == "main");

    CHECK(sample.run({"budget", "light", "ls1", "--role", "fill"}).exitCode == kExitBadArguments);
    const auto back = sample.run({"budget", "light", "ls1", "--role", "default"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK_FALSE(savedBudget(sample).contains("light_budget"));
}

TEST_CASE("budget cull turns culling on and sets a distance for a size class", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-cull");
    sample.drawRoomSquare();
    const auto on = sample.run({"budget", "cull", "--enabled", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("command") == "budget cull");
    const auto& classes = on.answer.at("result").at("cull").at("classes");
    CHECK_THAT(classes.at(0).at("distance").get<double>(), WithinAbs(10.0, 1e-9));
    CHECK_THAT(classes.at(1).at("distance").get<double>(), WithinAbs(25.0, 1e-9));
    CHECK_THAT(classes.at(2).at("distance").get<double>(), WithinAbs(60.0, 1e-9));
    CHECK(savedBudget(sample).at("cull").at("enabled") == true);

    const auto set = sample.run({"budget", "cull", "--distance", "tiny=5", "--distance", "medium=never"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& changed = set.answer.at("result").at("cull").at("classes");
    CHECK_THAT(changed.at(0).at("distance").get<double>(), WithinAbs(5.0, 1e-9));
    CHECK_THAT(changed.at(1).at("distance").get<double>(), WithinAbs(25.0, 1e-9));
    CHECK_THAT(changed.at(2).at("distance").get<double>(), WithinAbs(0.0, 1e-9));
    CHECK(savedBudget(sample).at("cull").at("distances").at("medium") == 0.0);

    const auto fallback = sample.run({"budget", "cull", "--distance", "tiny=default"});
    REQUIRE(fallback.exitCode == kExitOk);
    CHECK_FALSE(savedBudget(sample).at("cull").at("distances").contains("tiny"));

    const auto reset1 = sample.run({"budget", "cull", "--reset"});
    REQUIRE(reset1.exitCode == kExitOk);
    CHECK(reset1.answer.at("result").at("is_default") == true);
    CHECK_FALSE(savedBudget(sample).contains("cull"));
}

TEST_CASE("budget cull refuses an unknown class and a distance out of range", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-cull-bad");
    sample.drawRoomSquare();
    const auto unknown = sample.run({"budget", "cull", "--distance", "huge=10"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "invalid_value");
    const auto tooNear = sample.run({"budget", "cull", "--distance", "tiny=0.2"});
    CHECK(tooNear.exitCode == kExitFailed);
    CHECK(errorCode(tooNear) == "invalid_value");
    CHECK(sample.run({"budget", "cull", "--distance", "tiny"}).exitCode == kExitFailed);
    CHECK_FALSE(savedBudget(sample).contains("cull"));
}

TEST_CASE("budget far sets the far version and refuses numbers out of range", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-far");
    sample.drawRoomSquare();
    const auto set = sample.run({"budget", "far", "--enabled", "on", "--texture-size", "2048", "--triangles", "5000",
                                 "--distance", "300"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "budget far");
    const auto& farJson = set.answer.at("result").at("far_proxy");
    CHECK(farJson.at("enabled") == true);
    CHECK(farJson.at("unreal_sends") == true);
    CHECK(farJson.at("chosen") == true);
    CHECK(farJson.at("texture_size") == 2048);
    CHECK(farJson.at("triangles") == 5000);
    CHECK_THAT(farJson.at("distance").get<double>(), WithinAbs(300.0, 1e-9));
    CHECK(savedBudget(sample).at("far_proxy").at("texture_size") == 2048);

    const auto size = sample.run({"budget", "far", "--texture-size", "1000"});
    CHECK(size.exitCode == kExitFailed);
    CHECK(errorCode(size) == "invalid_value");
    CHECK(sample.run({"budget", "far", "--triangles", "50"}).exitCode == kExitFailed);
    CHECK(sample.run({"budget", "far", "--distance", "2"}).exitCode == kExitFailed);
    CHECK(sample.run({"budget", "far", "--distance", "tooNear"}).exitCode == kExitFailed);
    CHECK(savedBudget(sample).at("far_proxy").at("texture_size") == 2048);

    const auto reset1 = sample.run({"budget", "far", "--reset"});
    REQUIRE(reset1.exitCode == kExitOk);
    CHECK_FALSE(savedBudget(sample).contains("far_proxy"));

    const auto off = sample.run({"budget", "far", "--enabled", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("far_proxy").at("enabled") == false);
    CHECK(off.answer.at("result").at("far_proxy").at("unreal_sends") == false);
    CHECK(off.answer.at("result").at("far_proxy").at("chosen") == true);
    CHECK(savedBudget(sample).at("far_proxy").at("enabled") == false);
    const auto shown = sample.run({"budget", "far"});
    CHECK(shown.answer.at("result").at("far_proxy").at("unreal_sends") == false);
    REQUIRE(sample.run({"budget", "far", "--reset"}).exitCode == kExitOk);
    CHECK_FALSE(savedBudget(sample).contains("far_proxy"));
    CHECK(sample.run({"budget", "far"}).answer.at("result").at("far_proxy").at("unreal_sends") == true);
}

TEST_CASE("export budget shows the choices that are set and export budget set --reset clears them", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-export-budget");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"budget", "cull", "--enabled", "on"}).exitCode == kExitOk);
    const auto shown = sample.run({"export", "budget"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("budget").at("cull").at("enabled") == true);
    CHECK(shown.answer.at("result").at("is_default") == false);
    const auto cleared = sample.run({"export", "budget", "set", "--reset"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("is_default") == true);
    CHECK_FALSE(savedBudget(sample).contains("cull"));
}

TEST_CASE("budget show lists what the last export did with the choices", "[cli][budget][choices]") {
    ChoiceSettingsReset reset;
    Sample sample("choices-last");
    sample.drawRoomSquare();
    const fs::path fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    REQUIRE(sample.run({"export", "--blender", utf8(fake)}).exitCode == kExitOk);

    const fs::path file = sample.folder / "export" / "export_report.json";
    nlohmann::json report = nlohmann::json::parse(readFile(file));
    report["budget"] = {{"limits", {{"materials", 16}, {"texture_size", nullptr}, {"small_item_texture_size", nullptr},
                                     {"building_triangles", 3000000}, {"item_triangles", 150000}}},
                        {"materials", 1},
                        {"furniture_materials", 0},
                        {"slots", 1},
                        {"max_mesh_slots", 1},
                        {"max_slots_mesh", "SM_Flat"},
                        {"textures", nlohmann::json::array({{{"file", "T_Chair_BaseColor.png"},
                                                             {"width", 1024},
                                                             {"height", 1024},
                                                             {"source_width", 4096},
                                                             {"source_height", 4096},
                                                             {"bytes", 1000},
                                                             {"packed", nlohmann::json::array()},
                                                             {"part_kind", "item"}}})},
                        {"texture_bytes", 1000},
                        {"drawn_triangles", 10},
                        {"unique_triangles", 10},
                        {"items", nlohmann::json::array()},
                        {"instance_meshes", 0},
                        {"placements", 0},
                        {"hidden_faces_removed", 0},
                        {"light_budget", {{"lights", 2},
                                          {"shadow_lights", 1},
                                          {"fitted_ranges", 2},
                                          {"lost_shadows", nlohmann::json::array({{{"light", "l2"}, {"room", "r1"}}})}}},
                        {"culled_props", 9},
                        {"far_proxy", {{"file", "Flat_Far.fbx"},
                                       {"texture", "Flat_Far_BaseColor.png"},
                                       {"texture_size", 1024},
                                       {"triangles", 2800},
                                       {"source_triangles", 90000},
                                       {"distance", 200.0}}}};
    std::ofstream(file, std::ios::binary) << report.dump(2);

    const auto shown = sample.run({"budget", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    const auto& last = shown.answer.at("result").at("last_export");
    REQUIRE(last.is_object());
    CHECK(last.at("culled_props") == 9);
    CHECK(last.at("far_proxy").at("triangles") == 2800);
    CHECK(last.at("light_budget").at("lost_shadows").at(0).at("light") == "l2");
    CHECK(last.at("part_textures").at(0).at("part_kind") == "item");
    REQUIRE(shown.answer.contains("warnings"));
    CHECK(shown.answer.at("warnings").at(0).at("code") == "shadow_lost");
}
