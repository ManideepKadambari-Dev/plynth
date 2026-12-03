#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Sample;

TEST_CASE("opening corner add makes two joined windows at a corner and prints both ids", "[cli][corner]") {
    Sample sample("corner-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"opening", "corner", "add", "--point", "p1", "--width", "1", "--second-width", "1.4",
                                   "--sill", "0.8", "--height", "1.3"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "opening corner add");
    const auto& result = added.answer.at("result");
    REQUIRE(result.at("ids").size() == 2);
    const auto& first = result.at("first");
    const auto& second = result.at("second");
    CHECK(first.at("id") == result.at("ids").at(0));
    CHECK(second.at("id") == result.at("ids").at(1));
    CHECK(first.at("wall") == "w1");
    CHECK(first.at("type") == "window");
    CHECK(first.at("corner") == true);
    CHECK(second.at("corner") == true);
    CHECK_THAT(first.at("width").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(second.at("width").get<double>(), WithinAbs(1.4, 1e-9));
    CHECK_THAT(first.at("sill").get<double>(), WithinAbs(0.8, 1e-9));
    CHECK_THAT(second.at("height").get<double>(), WithinAbs(1.3, 1e-9));
    CHECK_FALSE(first.contains("corner_post"));
}

TEST_CASE("opening corner add with one width gives both windows that width and can set a post", "[cli][corner]") {
    Sample sample("corner-add-post");
    sample.drawRoomSquare();
    const auto added = sample.run({"opening", "corner", "add", "--point", "p1", "--width", "1.1", "--post", "0.1"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& result = added.answer.at("result");
    CHECK_THAT(result.at("first").at("width").get<double>(), WithinAbs(1.1, 1e-9));
    CHECK_THAT(result.at("second").at("width").get<double>(), WithinAbs(1.1, 1e-9));
    CHECK_THAT(result.at("first").at("corner_post").get<double>(), WithinAbs(0.1, 1e-9));
    CHECK_THAT(result.at("second").at("corner_post").get<double>(), WithinAbs(0.1, 1e-9));
}

TEST_CASE("opening corner add refuses a missing or unknown point, a bad post and a bad fill", "[cli][corner]") {
    Sample sample("corner-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"opening", "corner", "add"}).exitCode == kExitBadArguments);
    const auto unknown = sample.run({"opening", "corner", "add", "--point", "p99"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    CHECK(errorCode(sample.run({"opening", "corner", "add", "--point", "p1", "--post", "2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"opening", "corner", "add", "--point", "p1", "--fill", "sliding_door"})) == "invalid_value");
    CHECK(sample.run({"opening", "list"}).answer.at("result").at("openings").empty());
}

TEST_CASE("opening set changes the corner and the corner post, keeping the other value", "[cli][corner]") {
    Sample sample("corner-set");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "corner", "add", "--point", "p1", "--width", "1"}).exitCode == kExitOk);
    const auto idsOut = sample.run({"opening", "list"});
    REQUIRE(idsOut.exitCode == kExitOk);
    const std::string first = idsOut.answer.at("result").at("openings").at(0).at("id").get<std::string>();
    const std::string second = idsOut.answer.at("result").at("openings").at(1).at("id").get<std::string>();

    const auto post = sample.run({"opening", "set", first, "--corner-post", "0.12"});
    REQUIRE(post.exitCode == kExitOk);
    CHECK(post.answer.at("result").at("corner") == true);
    CHECK_THAT(post.answer.at("result").at("corner_post").get<double>(), WithinAbs(0.12, 1e-9));
    const auto other = sample.run({"opening", "show", second});
    CHECK_THAT(other.answer.at("result").at("corner_post").get<double>(), WithinAbs(0.12, 1e-9));

    const auto off = sample.run({"opening", "set", first, "--corner", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK_FALSE(off.answer.at("result").contains("corner"));

    const auto on = sample.run({"opening", "set", first, "--corner", "on", "--corner-post", "none"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("corner") == true);
    CHECK_FALSE(on.answer.at("result").contains("corner_post"));

    CHECK(errorCode(sample.run({"opening", "set", first, "--corner-post", "2"})) == "invalid_value");
    CHECK(sample.run({"opening", "set", first, "--corner-post", "wide"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"opening", "set", first, "--corner", "maybe"}).exitCode == kExitBadArguments);
}

TEST_CASE("opening set refuses a corner post asset when there is no library", "[cli][corner]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("corner-post-asset");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "corner", "add", "--point", "p1", "--post", "0.1"}).exitCode == kExitOk);
    const auto idsOut = sample.run({"opening", "list"});
    const std::string first = idsOut.answer.at("result").at("openings").at(0).at("id").get<std::string>();
    CHECK(errorCode(sample.run({"opening", "set", first, "--corner-post-asset", "post_01"})) == "no_library");
}
