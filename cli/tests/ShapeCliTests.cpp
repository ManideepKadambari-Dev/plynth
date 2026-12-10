#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// The saved plan of a sample.
nlohmann::json planOf(const Sample& sample) {
    return nlohmann::json::parse(readFile(sample.folder / "plan.json"));
}

// A sample with the room square, room r1, walls w1 to w4, and a door o1 on w1.
void drawHouse(const Sample& sample) {
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "2"}).exitCode == kExitOk);
}

}

TEST_CASE("room level puts a room above the floor and 0 puts it back", "[cli][shapes]") {
    Sample sample("shape-room-level");
    drawHouse(sample);
    const auto set = sample.run({"room", "level", "r1", "--offset", "0.45"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "room level");
    CHECK_THAT(set.answer.at("result").at("level_offset").get<double>(), WithinAbs(0.45, 1e-9));
    CHECK(set.answer.at("result").at("id") == "r1");
    CHECK_THAT(planOf(sample).at("floors").at(0).at("rooms").at(0).at("level_offset").get<double>(), WithinAbs(0.45, 1e-9));

    const auto list = sample.run({"room", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK_THAT(list.answer.at("result").at("rooms").at(0).at("level_offset").get<double>(), WithinAbs(0.45, 1e-9));

    const auto clear = sample.run({"room", "level", "r1", "--offset", "0"});
    REQUIRE(clear.exitCode == kExitOk);
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("rooms").at(0).contains("level_offset"));
}

TEST_CASE("room level refuses an offset out of range, an unknown room and a missing offset", "[cli][shapes]") {
    Sample sample("shape-room-level-bad");
    drawHouse(sample);
    const auto far = sample.run({"room", "level", "r1", "--offset", "3.5"});
    CHECK(far.exitCode == kExitFailed);
    CHECK(errorCode(far) == "invalid_value");
    CHECK(errorCode(sample.run({"room", "level", "r9", "--offset", "0.3"})) == "not_found");
    CHECK(sample.run({"room", "level", "r1"}).exitCode == kExitBadArguments);
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("rooms").at(0).contains("level_offset"));
}

TEST_CASE("floor steps turns the steps at doors off and on", "[cli][shapes]") {
    Sample sample("shape-floor-steps");
    drawHouse(sample);
    const auto off = sample.run({"floor", "steps", "--at-doors", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("floor") == "f1");
    CHECK(off.answer.at("result").at("steps_at_doors") == false);
    CHECK(planOf(sample).at("floors").at(0).at("steps_at_doors") == false);
    const auto info = sample.run({"floor", "list"});
    REQUIRE(info.exitCode == kExitOk);
    CHECK(info.answer.at("result").at("floors").at(0).at("steps_at_doors") == false);

    const auto on = sample.run({"floor", "steps", "--at-doors", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK_FALSE(planOf(sample).at("floors").at(0).contains("steps_at_doors"));
    CHECK(sample.run({"floor", "steps"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"floor", "steps", "--at-doors", "maybe"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"floor", "steps", "--floor", "f9", "--at-doors", "off"})) == "not_found");
}

TEST_CASE("wall lean sets the lean and the batter, keeps what is left out and --off clears both", "[cli][shapes]") {
    Sample sample("shape-wall-lean");
    drawHouse(sample);
    const auto lean = sample.run({"wall", "lean", "w2", "--lean", "8"});
    REQUIRE(lean.exitCode == kExitOk);
    CHECK_THAT(lean.answer.at("result").at("lean").get<double>(), WithinAbs(8.0, 1e-9));
    CHECK_THAT(lean.answer.at("result").at("batter").get<double>(), WithinAbs(0.0, 1e-9));

    const auto batter = sample.run({"wall", "lean", "w2", "--batter", "0.05"});
    REQUIRE(batter.exitCode == kExitOk);
    CHECK_THAT(batter.answer.at("result").at("lean").get<double>(), WithinAbs(8.0, 1e-9));
    CHECK_THAT(batter.answer.at("result").at("batter").get<double>(), WithinAbs(0.05, 1e-9));
    const auto saved = planOf(sample).at("floors").at(0).at("walls").at(1);
    CHECK_THAT(saved.at("lean").get<double>(), WithinAbs(8.0, 1e-9));
    CHECK_THAT(saved.at("batter").get<double>(), WithinAbs(0.05, 1e-9));
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("walls").at(0).contains("lean"));

    const auto shown = sample.run({"wall", "list"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK_THAT(shown.answer.at("result").at("walls").at(1).at("lean").get<double>(), WithinAbs(8.0, 1e-9));
    CHECK_FALSE(shown.answer.at("result").at("walls").at(0).contains("lean"));

    const auto off = sample.run({"wall", "lean", "w2", "--off"});
    REQUIRE(off.exitCode == kExitOk);
    const auto cleared = planOf(sample).at("floors").at(0).at("walls").at(1);
    CHECK_FALSE(cleared.contains("lean"));
    CHECK_FALSE(cleared.contains("batter"));
}

TEST_CASE("wall lean refuses values out of range, a batter that leaves no top and bad arguments", "[cli][shapes]") {
    Sample sample("shape-wall-lean-bad");
    drawHouse(sample);
    CHECK(errorCode(sample.run({"wall", "lean", "w1", "--lean", "60"})) == "invalid_value");
    const auto thin = sample.run({"wall", "lean", "w1", "--batter", "0.1"});
    CHECK(thin.exitCode == kExitFailed);
    CHECK(errorCode(thin) == "invalid_value");
    CHECK(errorCode(sample.run({"wall", "lean", "w9", "--lean", "5"})) == "not_found");
    CHECK(sample.run({"wall", "lean", "w1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "lean", "w1", "--off", "--lean", "5"}).exitCode == kExitBadArguments);
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("walls").at(0).contains("lean"));
}

TEST_CASE("opening jali sets the pattern and the fill and --off takes them off", "[cli][shapes]") {
    Sample sample("shape-jali");
    drawHouse(sample);
    const auto set = sample.run({"opening", "jali", "o1", "--pattern", "star", "--thickness", "0.06"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& result = set.answer.at("result");
    CHECK(result.at("fill") == "jali");
    CHECK(result.at("jali").at("pattern") == "star");
    CHECK_THAT(result.at("jali").at("thickness").get<double>(), WithinAbs(0.06, 1e-9));
    CHECK_THAT(result.at("jali").at("depth").get<double>(), WithinAbs(0.05, 1e-9));
    CHECK(result.at("jali").at("image").is_null());
    const auto saved = planOf(sample).at("floors").at(0).at("openings").at(0);
    CHECK(saved.at("fill") == "jali");
    CHECK(saved.at("jali").at("pattern") == "star");

    const auto image = sample.run({"opening", "jali", "o1", "--image", "patterns\\screen.png"});
    REQUIRE(image.exitCode == kExitOk);
    CHECK(image.answer.at("result").at("jali").at("pattern") == "image");
    CHECK(image.answer.at("result").at("jali").at("image") == "patterns/screen.png");

    const auto off = sample.run({"opening", "jali", "o1", "--off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("jali").is_null());
    const auto cleared = planOf(sample).at("floors").at(0).at("openings").at(0);
    CHECK_FALSE(cleared.contains("jali"));
    CHECK(cleared.at("fill").is_null());
}

TEST_CASE("opening jali refuses bad values and bad arguments", "[cli][shapes]") {
    Sample sample("shape-jali-bad");
    drawHouse(sample);
    CHECK(errorCode(sample.run({"opening", "jali", "o1", "--depth", "0.5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"opening", "jali", "o1", "--image", "../outside.png"})) == "invalid_value");
    CHECK(errorCode(sample.run({"opening", "jali", "o1", "--pattern", "image"})) == "invalid_value");
    CHECK(errorCode(sample.run({"opening", "jali", "o9", "--pattern", "star"})) == "not_found");
    CHECK(sample.run({"opening", "jali", "o1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"opening", "jali", "o1", "--off", "--pattern", "star"}).exitCode == kExitBadArguments);
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("openings").at(0).contains("jali"));
}

TEST_CASE("opening jali refuses an asset the library does not have", "[cli][shapes]") {
    Sample sample("shape-jali-asset");
    drawHouse(sample);
    const auto refused = sample.run({"opening", "jali", "o1", "--asset", "no_such_asset"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("openings").at(0).contains("jali"));
}

TEST_CASE("decal add, set, list and remove work on a wall and on the floor", "[cli][shapes]") {
    Sample sample("shape-decal");
    drawHouse(sample);
    const auto wall = sample.run({"decal", "add", "--decal", "damp_stain", "--wall", "w2", "--side", "left", "--x", "5",
                                   "--y", "5", "--z", "0.4", "--width", "0.6", "--height", "0.9"});
    REQUIRE(wall.exitCode == kExitOk);
    const auto& made = wall.answer.at("result");
    CHECK(made.at("id") == "dc1");
    CHECK(made.at("floor") == "f1");
    CHECK(made.at("surface") == "wall");
    CHECK(made.at("wall") == "w2");
    CHECK(made.at("side") == "left");
    CHECK(made.at("asset").is_null());
    CHECK_THAT(made.at("z").get<double>(), WithinAbs(0.4, 1e-9));

    const auto floor = sample.run({"decal", "add", "--decal", "crack_1", "--surface", "floor", "--x", "3", "--y", "5",
                                    "--rotation", "-90"});
    REQUIRE(floor.exitCode == kExitOk);
    CHECK(floor.answer.at("result").at("surface") == "floor");
    CHECK(floor.answer.at("result").at("wall").is_null());
    CHECK_THAT(floor.answer.at("result").at("z").get<double>(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(floor.answer.at("result").at("rotation").get<double>(), WithinAbs(270.0, 1e-9));

    const auto list = sample.run({"decal", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("decals").size() == 2);
    CHECK(sample.run({"decal", "list", "--floor", "f1"}).answer.at("result").at("decals").size() == 2);
    CHECK(errorCode(sample.run({"decal", "list", "--floor", "f9"})) == "not_found");

    const auto set = sample.run({"decal", "set", "dc2", "--width", "2", "--decal", "crack_2"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("decal") == "crack_2");
    CHECK_THAT(set.answer.at("result").at("width").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK_THAT(set.answer.at("result").at("height").get<double>(), WithinAbs(0.5, 1e-9));

    const auto moved = sample.run({"decal", "set", "dc1", "--surface", "ceiling"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("surface") == "ceiling");
    CHECK(moved.answer.at("result").at("wall").is_null());

    const auto removed = sample.run({"decal", "remove", "dc1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "dc1");
    CHECK(planOf(sample).at("floors").at(0).at("decals").size() == 1);
    REQUIRE(sample.run({"decal", "remove", "dc2"}).exitCode == kExitOk);
    CHECK_FALSE(planOf(sample).at("floors").at(0).contains("decals"));
}

TEST_CASE("decal commands refuse bad input and leave the plan as it was", "[cli][shapes]") {
    Sample sample("shape-decal-bad");
    drawHouse(sample);
    CHECK(sample.run({"decal", "add", "--surface", "floor", "--x", "1", "--y", "1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"decal", "add", "--decal", "stain", "--x", "1", "--y", "1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"decal", "add", "--decal", "stain", "--surface", "floor"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"decal", "add", "--decal", "stain", "--wall", "w2", "--x", "1", "--y", "1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"decal", "add", "--decal", "stain", "--wall", "w9", "--side", "left", "--x", "1", "--y", "1"})) ==
          "not_found");
    CHECK(errorCode(sample.run({"decal", "add", "--decal", "stain", "--surface", "floor", "--x", "1", "--y", "1", "--width", "0"})) ==
          "invalid_value");
    CHECK(errorCode(sample.run({"decal", "set", "dc9", "--width", "1"})) == "not_found");
    CHECK(sample.run({"decal", "set", "dc9"}).exitCode == kExitBadArguments);
    CHECK_FALSE(planOf(sample).at("floors").at(0).contains("decals"));
}

TEST_CASE("deleting a wall with the wall remove command also removes its decals", "[cli][shapes]") {
    Sample sample("shape-decal-wall-remove");
    drawHouse(sample);
    REQUIRE(sample.run({"decal", "add", "--decal", "stain", "--wall", "w2", "--side", "left", "--x", "5", "--y", "5"}).exitCode ==
            kExitOk);
    REQUIRE(sample.run({"wall", "remove", "w2", "--cascade"}).exitCode == kExitOk);
    CHECK(sample.run({"decal", "list"}).answer.at("result").at("decals").empty());
}

TEST_CASE("shell add makes a round shell with openings and list, set and remove work on it", "[cli][shapes]") {
    Sample sample("shape-shell");
    drawHouse(sample);
    const auto added = sample.run({"shell", "add", "--circle", "3,5,2", "--segments", "16", "--rise", "2.5", "--thickness", "0.25",
                                    "--door", "90,0.9,2.1", "--window", "200,1,1.2,0.9"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& shell = added.answer.at("result");
    CHECK(shell.at("id") == "sh1");
    CHECK(shell.at("type") == "dome");
    CHECK(shell.at("outline").size() == 16);
    CHECK_THAT(shell.at("outline").at(0).at(0).get<double>(), WithinAbs(5.0, 1e-9));
    CHECK_THAT(shell.at("outline").at(0).at(1).get<double>(), WithinAbs(5.0, 1e-9));
    CHECK_THAT(shell.at("rise").get<double>(), WithinAbs(2.5, 1e-9));
    REQUIRE(shell.at("openings").size() == 2);
    CHECK(shell.at("openings").at(0).at("id") == "so1");
    CHECK(shell.at("openings").at(0).at("type") == "door");
    CHECK(shell.at("openings").at(1).at("type") == "window");
    CHECK(shell.at("openings").at(1).at("id") == "so2");
    CHECK(planOf(sample).at("floors").at(0).at("shells").at(0).at("openings").size() == 2);

    const auto list = sample.run({"shell", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("shells").size() == 1);

    const auto type = sample.run({"shell", "set", "sh1", "--type", "cone", "--rise", "4"});
    REQUIRE(type.exitCode == kExitOk);
    CHECK(type.answer.at("result").at("type") == "cone");
    CHECK(type.answer.at("result").at("openings").size() == 2);

    const auto none = sample.run({"shell", "set", "sh1", "--no-openings"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("openings").empty());

    const auto door = sample.run({"shell", "set", "sh1", "--door", "0,1,2.2"});
    REQUIRE(door.exitCode == kExitOk);
    CHECK(door.answer.at("result").at("openings").size() == 1);

    const auto removed = sample.run({"shell", "remove", "sh1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK_FALSE(planOf(sample).at("floors").at(0).contains("shells"));
}

TEST_CASE("shell types lists dome, cone and geodesic and add and set refuse any other type", "[cli][shapes]") {
    Sample sample("shape-shell-types");
    drawHouse(sample);
    const auto types = sample.run({"shell", "types"});
    REQUIRE(types.exitCode == kExitOk);
    const auto& list = types.answer.at("result").at("types");
    REQUIRE(list.size() >= 3);
    CHECK(list.at(0).at("id") == "dome");
    CHECK(list.at(1).at("id") == "cone");
    CHECK(list.at(2).at("id") == "geodesic");
    CHECK_FALSE(list.at(0).at("description").get<std::string>().empty());

    CHECK(sample.run({"shell", "add", "--circle", "3,5,2", "--type", "vault"}).exitCode == kExitBadArguments);
    REQUIRE(sample.run({"shell", "add", "--circle", "3,5,2", "--type", "geodesic", "--rise", "2.5"}).exitCode == kExitOk);
    CHECK(sample.run({"shell", "set", "sh1", "--type", "hyperbolic"}).exitCode == kExitBadArguments);
    CHECK(planOf(sample).at("floors").at(0).at("shells").at(0).at("type") == "geodesic");
}

TEST_CASE("shell list shows the problems the build would report", "[cli][shapes]") {
    Sample sample("shape-shell-problems");
    drawHouse(sample);
    REQUIRE(sample.run({"shell", "add", "--circle", "3,5,2", "--rise", "2.5", "--door", "90,0.9,2.1"}).exitCode == kExitOk);
    const auto fine = sample.run({"shell", "list"});
    CHECK_FALSE(fine.answer.at("result").at("shells").at(0).contains("problems"));
    REQUIRE(sample.run({"shell", "set", "sh1", "--door", "90,0.9,2.45"}).exitCode == kExitOk);
    const auto tall = sample.run({"shell", "list"});
    const auto& problems = tall.answer.at("result").at("shells").at(0).at("problems");
    REQUIRE(problems.size() == 1);
    CHECK(problems.at(0).at("code") == "shell_opening_too_high");
    CHECK(problems.at(0).at("severity") == "warning");
}

TEST_CASE("shell commands refuse bad input and leave the plan as it was", "[cli][shapes]") {
    Sample sample("shape-shell-bad");
    drawHouse(sample);
    CHECK(sample.run({"shell", "add"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"shell", "add", "--circle", "3,5"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"shell", "add", "--circle", "3,5,2", "--outline", "0,0", "1,0", "1,1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"shell", "add", "--circle", "3,5,2", "--segments", "3"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"shell", "add", "--circle", "3,5,2", "--door", "90,1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"shell", "add", "--circle", "3,5,2", "--rise", "80"})) == "invalid_value");
    CHECK(errorCode(sample.run({"shell", "add", "--outline", "0,0", "1,0"})) == "invalid_value");
    CHECK(errorCode(sample.run({"shell", "set", "sh9", "--rise", "3"})) == "not_found");
    CHECK(sample.run({"shell", "set", "sh9"}).exitCode == kExitBadArguments);
    CHECK_FALSE(planOf(sample).at("floors").at(0).contains("shells"));
}

TEST_CASE("a plan with shape fields is saved as plan 15 and read again by every command", "[cli][shapes]") {
    Sample sample("shape-version");
    drawHouse(sample);
    REQUIRE(sample.run({"wall", "lean", "w1", "--lean", "5"}).exitCode == kExitOk);
    CHECK(planOf(sample).at("version") == 15);
    const auto info = sample.run({"project", "info"});
    REQUIRE(info.exitCode == kExitOk);
    CHECK(info.answer.at("result").at("plan").at("version") == 15);
}

TEST_CASE("room ceiling sets a room's own ceiling height and none clears it", "[cli][shapes]") {
    Sample sample("shape-room-ceiling");
    drawHouse(sample);
    const auto set = sample.run({"room", "ceiling", "r1", "--height", "4.5"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK_THAT(set.answer.at("result").at("ceiling_height").get<double>(), WithinAbs(4.5, 1e-9));
    CHECK_THAT(planOf(sample).at("floors").at(0).at("rooms").at(0).at("ceiling_height").get<double>(), WithinAbs(4.5, 1e-9));
    CHECK_THAT(sample.run({"room", "list"}).answer.at("result").at("rooms").at(0).at("ceiling_height").get<double>(),
               WithinAbs(4.5, 1e-9));

    const auto far = sample.run({"room", "ceiling", "r1", "--height", "20"});
    CHECK(far.exitCode == kExitFailed);
    CHECK(errorCode(far) == "invalid_value");
    CHECK(errorCode(sample.run({"room", "ceiling", "r9", "--height", "3"})) == "not_found");
    CHECK(sample.run({"room", "ceiling", "r1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"room", "ceiling", "r1", "--height", "tall"}).exitCode == kExitBadArguments);

    const auto none = sample.run({"room", "ceiling", "r1", "--height", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("ceiling_height").is_null());
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("rooms").at(0).contains("ceiling_height"));
}

TEST_CASE("opening patterns lists the jali registry and the picture mask, and a bad pattern is refused", "[cli][shapes][jali]") {
    Sample sample("shape-jali-patterns");
    drawHouse(sample);
    const auto list = sample.run({"opening", "patterns"});
    REQUIRE(list.exitCode == kExitOk);
    std::vector<std::string> ids;
    for (const auto& entry : list.answer.at("result").at("patterns")) {
        ids.push_back(entry.at("id").get<std::string>());
        CHECK_FALSE(entry.at("name").get<std::string>().empty());
    }
    for (const char* id : {"floral", "hexagonal", "image", "lattice", "perforated", "star"}) {
        INFO(id);
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
    }
    const auto refused = sample.run({"opening", "jali", "o1", "--pattern", "moire"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "not_found");
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("openings").at(0).contains("jali"));
    CHECK(sample.run({"opening", "jali", "o1", "--pattern", "hexagonal"}).exitCode == kExitOk);
}

TEST_CASE("the jali fill can be set from opening set on a window and is refused on a door", "[cli][shapes][jali]") {
    Sample sample("shape-jali-fill");
    drawHouse(sample);
    REQUIRE(sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    const auto set = sample.run({"opening", "set", "o2", "--fill", "jali"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(planOf(sample).at("floors").at(0).at("openings").at(1).at("fill") == "jali");
    CHECK(errorCode(sample.run({"opening", "set", "o1", "--fill", "jali"})) == "invalid_value");
    const auto fills = sample.run({"opening", "fills"});
    REQUIRE(fills.exitCode == kExitOk);
    bool listed = false;
    for (const auto& fill : fills.answer.at("result").at("fills")) {
        listed = listed || fill.at("id") == "jali";
    }
    CHECK(listed);
}

TEST_CASE("decal catalog and decal rules list the library", "[cli][shapes][decal]") {
    Sample sample("shape-decal-catalog");
    const auto catalog = sample.run({"decal", "catalog"});
    REQUIRE(catalog.exitCode == kExitOk);
    const auto& decals = catalog.answer.at("result").at("decals");
    CHECK(decals.size() >= 12);
    bool crack = false;
    for (const auto& entry : decals) {
        CHECK(entry.at("width").get<double>() > 0.0);
        CHECK_FALSE(entry.at("surfaces").empty());
        if (entry.at("id") == "decal_wall_crack") {
            crack = true;
            CHECK(entry.at("category") == "crack");
        }
    }
    CHECK(crack);
    const auto rules = sample.run({"decal", "rules"});
    REQUIRE(rules.exitCode == kExitOk);
    CHECK(rules.answer.at("result").at("rules").size() >= 3);
}

TEST_CASE("decal add takes the size of a library decal when none is given", "[cli][shapes][decal]") {
    Sample sample("shape-decal-defaults");
    drawHouse(sample);
    const auto added = sample.run({"decal", "add", "--decal", "decal_ground_dirt", "--wall", "w1", "--side", "left", "--x", "1",
                                    "--y", "0"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK_THAT(added.answer.at("result").at("width").get<double>(), WithinAbs(1.6, 1e-9));
    CHECK_THAT(added.answer.at("result").at("height").get<double>(), WithinAbs(0.5, 1e-9));
    CHECK_THAT(added.answer.at("result").at("z").get<double>(), WithinAbs(0.3, 1e-9));
}

TEST_CASE("decal place lays decals by a rule in one step and refuses an unknown rule or decal", "[cli][shapes][decal]") {
    Sample sample("shape-decal-place");
    drawHouse(sample);
    const auto placed = sample.run({"decal", "place", "--rule", "near_ground", "--seed", "3"});
    REQUIRE(placed.exitCode == kExitOk);
    const auto& result = placed.answer.at("result");
    CHECK(result.at("rule") == "near_ground");
    CHECK(result.at("added").get<int>() >= 1);
    CHECK(result.at("added").get<int>() == static_cast<int>(result.at("decals").size()));
    CHECK(planOf(sample).at("floors").at(0).at("decals").size() == result.at("decals").size());
    CHECK(result.at("decals").at(0).at("decal") == "decal_ground_dirt");
    const auto again = sample.run({"decal", "place", "--rule", "near_ground", "--seed", "3", "--decal", "decal_soot"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("decals").at(0).at("decal") == "decal_soot");
    CHECK(errorCode(sample.run({"decal", "place", "--rule", "no_such_rule"})) == "not_found");
    CHECK(errorCode(sample.run({"decal", "place", "--rule", "near_ground", "--decal", "no_such_decal"})) == "not_found");
    CHECK(sample.run({"decal", "place"}).exitCode == kExitBadArguments);
}

namespace {

// A house of two floors, both 3 m high with 0.2 m slabs, and the square room r1 on the first.
void drawTwoFloors(const Sample& sample) {
    sample.drawRoomSquare();
    REQUIRE(sample.run({"floor", "set", "--floor", "f1", "--ceiling-height", "3", "--slab-thickness", "0.2"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "add", "--ceiling-height", "3"}).exitCode == kExitOk);
}

}

TEST_CASE("room ceiling above the storey makes a double height room and says so", "[cli][doubleheight]") {
    Sample sample("double-height-ceiling");
    drawTwoFloors(sample);
    const auto plain = sample.run({"room", "ceiling", "r1", "--height", "2.5"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK(plain.answer.at("result").at("double_height") == false);

    const auto tall = sample.run({"room", "ceiling", "r1", "--height", "6.2"});
    REQUIRE(tall.exitCode == kExitOk);
    const auto& result = tall.answer.at("result");
    CHECK(result.at("double_height") == true);
    CHECK_THAT(result.at("ceiling").get<double>(), WithinAbs(6.2, 1e-9));
    CHECK_THAT(result.at("storey").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK(result.at("upper_floor") == "f2");
    CHECK(result.at("gallery_railing") == true);

    const auto held = sample.run({"room", "ceiling", "r1", "--height", "8"});
    REQUIRE(held.exitCode == kExitOk);
    CHECK_THAT(held.answer.at("result").at("ceiling").get<double>(), WithinAbs(6.2, 1e-9));
    CHECK_THAT(held.answer.at("result").at("ceiling_height").get<double>(), WithinAbs(8.0, 1e-9));

    const auto none = sample.run({"room", "ceiling", "r1", "--height", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("double_height") == false);
}

TEST_CASE("room ceiling above the storey of the top floor is not double height", "[cli][doubleheight]") {
    Sample sample("double-height-top");
    drawHouse(sample);
    REQUIRE(sample.run({"floor", "set", "--floor", "f1", "--ceiling-height", "3"}).exitCode == kExitOk);
    const auto tall = sample.run({"room", "ceiling", "r1", "--height", "5"});
    REQUIRE(tall.exitCode == kExitOk);
    CHECK(tall.answer.at("result").at("double_height") == false);
    const auto list = sample.run({"room", "double-height"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("rooms").empty());
}

TEST_CASE("room gallery sets the rail and keeps what is left out", "[cli][doubleheight]") {
    Sample sample("double-height-gallery");
    drawTwoFloors(sample);
    REQUIRE(sample.run({"room", "ceiling", "r1", "--height", "6.2"}).exitCode == kExitOk);

    const auto off = sample.run({"room", "gallery", "r1", "--railing", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("command") == "room gallery");
    CHECK(off.answer.at("result").at("gallery_railing") == false);
    CHECK(planOf(sample).at("floors").at(0).at("rooms").at(0).at("gallery_railing") == false);

    const auto style = sample.run({"room", "gallery", "r1", "--style", "posts_rails"});
    REQUIRE(style.exitCode == kExitOk);
    CHECK(style.answer.at("result").at("gallery_railing") == false);
    CHECK(style.answer.at("result").at("gallery_railing_style") == "posts_rails");

    const auto list = sample.run({"room", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("rooms").at(0).at("gallery_railing") == false);

    const auto on = sample.run({"room", "gallery", "r1", "--railing", "on", "--style", "none"});
    REQUIRE(on.exitCode == kExitOk);
    const auto room = planOf(sample).at("floors").at(0).at("rooms").at(0);
    CHECK_FALSE(room.contains("gallery_railing"));
    CHECK_FALSE(room.contains("gallery_railing_style"));
}

TEST_CASE("room gallery refuses a missing option, an unknown style and an unknown room", "[cli][doubleheight]") {
    Sample sample("double-height-gallery-bad");
    drawTwoFloors(sample);
    CHECK(sample.run({"room", "gallery", "r1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"room", "gallery", "r1", "--railing", "maybe"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"room", "gallery", "r1", "--style", "no_such_style"})) == "invalid_value");
    CHECK(errorCode(sample.run({"room", "gallery", "r9", "--railing", "off"})) == "not_found");
    CHECK_FALSE(planOf(sample).at("floors").at(0).at("rooms").at(0).contains("gallery_railing"));
}

TEST_CASE("room double-height lists the rooms and the problems of the floor above", "[cli][doubleheight]") {
    Sample sample("double-height-list");
    drawTwoFloors(sample);
    REQUIRE(sample.run({"room", "ceiling", "r1", "--height", "6.2"}).exitCode == kExitOk);
    const auto list = sample.run({"room", "double-height"});
    REQUIRE(list.exitCode == kExitOk);
    const auto& rooms = list.answer.at("result").at("rooms");
    REQUIRE(rooms.size() == 1);
    CHECK(rooms.at(0).at("room") == "r1");
    CHECK(rooms.at(0).at("floor") == "f1");
    CHECK(rooms.at(0).at("upper_floor") == "f2");
    CHECK_THAT(rooms.at(0).at("ceiling").get<double>(), WithinAbs(6.2, 1e-9));
    CHECK(rooms.at(0).at("raised_walls").size() == 4);
    CHECK(list.answer.at("result").at("problems").empty());
    CHECK(sample.run({"room", "double-height", "--floor", "f2"}).answer.at("result").at("rooms").empty());
    CHECK(errorCode(sample.run({"room", "double-height", "--floor", "f9"})) == "not_found");
}
