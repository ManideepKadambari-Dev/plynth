#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <nlohmann/json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::MaterialLibrary;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

namespace {

// The id of the one room of a sample drawn with drawRoomSquare.
std::string roomId(const Sample& sample) {
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    return plan.at("floors").at(0).at("rooms").at(0).at("id").get<std::string>();
}

// The slot names of a surface list answer.
std::vector<std::string> slotNames(const plynth::cli::testing::Outcome& outcome) {
    std::vector<std::string> out;
    for (const auto& entry : outcome.answer.at("result").at("surfaces")) {
        out.push_back(entry.at("slot").get<std::string>());
    }
    return out;
}

}

TEST_CASE("surface uv set places a texture, keeps what is left out and resets", "[cli][surfaceuv]") {
    Sample sample("surface-uv-set");
    sample.drawRoomSquare();
    const std::string floor = "Floor_" + roomId(sample);

    const auto set = sample.run({"surface", "uv", "set", floor, "--offset", "0.25,0.5", "--rotation", "30"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "surface uv set");
    const auto& placement = set.answer.at("result").at("placement");
    CHECK(placement.at("offset") == nlohmann::json::array({0.25, 0.5}));
    CHECK(placement.at("rotation") == 30.0);
    CHECK(placement.at("tile_size").is_null());
    CHECK(set.answer.at("result").at("known") == true);

    const auto tile = sample.run({"surface", "uv", "set", floor, "--tile-size", "0.8"});
    REQUIRE(tile.exitCode == kExitOk);
    CHECK(tile.answer.at("result").at("placement").at("rotation") == 30.0);
    CHECK(tile.answer.at("result").at("placement").at("tile_size") == 0.8);

    const auto saved = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(saved.at("surface_uvs").at(0).at("slot") == floor);

    const auto listed = sample.run({"surface", "uv", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("count") == 1);

    const auto reset = sample.run({"surface", "uv", "set", floor, "--reset"});
    REQUIRE(reset.exitCode == kExitOk);
    CHECK(reset.answer.at("result").at("placement").is_null());
    const auto after = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(after.contains("surface_uvs"));
}

TEST_CASE("surface uv set refuses bad values and options", "[cli][surfaceuv]") {
    Sample sample("surface-uv-bad");
    sample.drawRoomSquare();
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor_r1"})) == "bad_arguments");
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor_r1", "--reset", "--rotation", "5"})) == "bad_arguments");
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor r1", "--rotation", "5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor_r1", "--rotation", "400"})) == "invalid_value");
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor_r1", "--offset", "1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"surface", "uv", "set", "Floor_r1", "--tile-size", "500"})) == "invalid_value");
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("surface_uvs"));
}

TEST_CASE("surface list names the wall sides and room surfaces of the plan", "[cli][surfaceuv]") {
    Sample sample("surface-list");
    sample.drawRoomSquare();
    const auto listed = sample.run({"surface", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const std::vector<std::string> names = slotNames(listed);
    CHECK(std::find(names.begin(), names.end(), "Wall_w1_Left") != names.end());
    CHECK(std::find(names.begin(), names.end(), "Floor_" + roomId(sample)) != names.end());

    const auto walls = sample.run({"surface", "list", "--kind", "wall_face"});
    REQUIRE(walls.exitCode == kExitOk);
    for (const auto& entry : walls.answer.at("result").at("surfaces")) {
        CHECK(entry.at("kind") == "wall_face");
        CHECK(entry.at("placement").is_null());
    }
    CHECK(errorCode(sample.run({"surface", "list", "--kind", "door"})) == "invalid_value");
}

TEST_CASE("select set places textures on the surfaces of the walls and rooms a rule picks", "[cli][surfaceuv][select]") {
    Sample sample("surface-select");
    sample.drawRoomSquare();
    const std::string room = roomId(sample);

    const auto rooms = sample.run({"select", "set", "--kind", "room", "--uv-rotation", "90", "--uv-surface", "floor"});
    REQUIRE(rooms.exitCode == kExitOk);
    const auto& entry = rooms.answer.at("result").at("parts").at(0);
    REQUIRE(entry.at("surface_uvs").size() == 1);
    CHECK(entry.at("surface_uvs").at(0).at("slot") == "Floor_" + room);
    CHECK(entry.at("surface_uvs").at(0).at("rotation") == 90.0);

    const auto walls = sample.run({"select", "set", "--kind", "wall", "--id", "w1", "--uv-offset", "0.5,0", "--tile-size", "2"});
    REQUIRE(walls.exitCode == kExitOk);
    CHECK(walls.answer.at("result").at("parts").at(0).at("surface_uvs").size() == 2);

    const auto plain = sample.run({"select", "list", "--kind", "wall", "--id", "w2"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").at("parts").at(0).contains("surface_uvs"));

    const auto reset = sample.run({"select", "set", "--kind", "wall", "--uv-reset"});
    REQUIRE(reset.exitCode == kExitOk);
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    REQUIRE(plan.at("surface_uvs").size() == 1);
    CHECK(plan.at("surface_uvs").at(0).at("slot") == "Floor_" + room);

    CHECK(errorCode(sample.run({"select", "set", "--kind", "opening", "--uv-rotation", "5"})) == "bad_arguments");
    CHECK(errorCode(sample.run({"select", "set", "--kind", "wall", "--uv-rotation", "5", "--uv-surface", "floor"})) ==
          "bad_arguments");
}

TEST_CASE("materials set keeps a material's texture placement in info.json", "[cli][surfaceuv][materials]") {
    MaterialLibrary library("materials-uv");
    const auto plain = runChecked({"materials", "info", "oak_planks"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("uv_offset"));

    const auto set = runChecked({"materials", "set", "oak_planks", "--uv-offset=-0.25,0.5", "--uv-rotation", "45"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("uv_offset") == nlohmann::json::array({-0.25, 0.5}));
    CHECK(set.answer.at("result").at("uv_rotation") == 45.0);
    CHECK(set.answer.at("result").at("state") == "ready");
    const std::string info = readFile(library.item("oak_planks") / "info.json");
    CHECK(info.find("\"uv_rotation\"") != std::string::npos);

    const auto shown = runChecked({"materials", "info", "oak_planks"});
    CHECK(shown.answer.at("result").at("uv_rotation") == 45.0);

    const auto cleared = runChecked({"materials", "set", "oak_planks", "--uv-offset", "0,0", "--uv-rotation", "0"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK_FALSE(cleared.answer.at("result").contains("uv_offset"));
    CHECK(readFile(library.item("oak_planks") / "info.json").find("uv_") == std::string::npos);

    CHECK(errorCode(runChecked({"materials", "set", "oak_planks", "--uv-rotation", "720"})) == "invalid_value");
    CHECK(errorCode(runChecked({"materials", "set", "oak_planks", "--uv-offset", "a,b"})) == "invalid_value");
}
