#include "SampleProject.h"

#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Sample;

TEST_CASE("lighting show gives the defaults and where the sun stands", "[cli][lighting]") {
    Sample sample("lighting-show");
    const auto shown = sample.run({"lighting", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "lighting show");
    const auto& result = shown.answer.at("result");
    CHECK(result.at("sun").at("enabled") == true);
    CHECK(result.at("sun").at("mode") == "time");
    CHECK(result.at("sun").at("time") == 15.0);
    CHECK(result.at("sun").at("latitude") == 45.0);
    CHECK(result.at("sun").at("north") == 0.0);
    CHECK(result.at("sun").at("strength") == 1.0);
    CHECK(result.at("sky").at("enabled") == true);
    CHECK(result.at("sky").at("strength") == 1.0);
    CHECK(result.at("resolved").at("elevation").get<double>() > 2.0);
    CHECK(result.at("resolved").at("direction").size() == 3);
    CHECK_THAT(result.at("resolved").at("sun_energy").get<double>(), WithinAbs(4.0, 1e-9));
}

TEST_CASE("lighting set changes the named fields, saves them and keeps the rest", "[cli][lighting]") {
    Sample sample("lighting-set");
    const auto set = sample.run({"lighting", "set", "--time", "9", "--latitude", "0", "--north", "90", "--sun-strength",
                                 "0.5", "--sky-strength", "2"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "lighting set");
    const auto& sun = set.answer.at("result").at("sun");
    CHECK(sun.at("mode") == "time");
    CHECK(sun.at("time") == 9.0);
    CHECK(sun.at("latitude") == 0.0);
    CHECK(sun.at("north") == 90.0);
    CHECK(sun.at("strength") == 0.5);
    CHECK(set.answer.at("result").at("sky").at("strength") == 2.0);
    CHECK(set.answer.at("result").at("sun").at("azimuth") == 225.0);

    const auto saved = nlohmann::json::parse(plynth::cli::testing::readFile(sample.folder / "project.json"));
    CHECK(saved.at("lighting").at("sun").at("time") == 9.0);
    CHECK(saved.at("lighting").at("sun").at("north") == 90.0);

    const auto off = sample.run({"lighting", "set", "--sun", "off", "--sky", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("sun").at("enabled") == false);
    CHECK(off.answer.at("result").at("sky").at("enabled") == false);
    CHECK(off.answer.at("result").at("sun").at("time") == 9.0);
    const auto on = sample.run({"lighting", "set", "--sun", "on"});
    CHECK(on.answer.at("result").at("sun").at("enabled") == true);
    CHECK(on.answer.at("result").at("sky").at("enabled") == false);
}

TEST_CASE("lighting set follows the mode the options name", "[cli][lighting]") {
    Sample sample("lighting-mode");
    const auto direction = sample.run({"lighting", "set", "--azimuth", "90", "--elevation", "30"});
    REQUIRE(direction.exitCode == kExitOk);
    const auto& sun = direction.answer.at("result");
    CHECK(sun.at("sun").at("mode") == "direction");
    CHECK_THAT(sun.at("resolved").at("azimuth").get<double>(), WithinAbs(90.0, 1e-6));
    CHECK_THAT(sun.at("resolved").at("elevation").get<double>(), WithinAbs(30.0, 1e-6));

    const auto time = sample.run({"lighting", "set", "--time", "12"});
    REQUIRE(time.exitCode == kExitOk);
    CHECK(time.answer.at("result").at("sun").at("mode") == "time");
    CHECK(time.answer.at("result").at("sun").at("azimuth") == 90.0);

    const auto back = sample.run({"lighting", "set", "--mode", "direction"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("sun").at("mode") == "direction");
    CHECK_THAT(back.answer.at("result").at("resolved").at("elevation").get<double>(), WithinAbs(30.0, 1e-6));

    const auto both = sample.run({"lighting", "set", "--mode", "time", "--time", "10", "--azimuth", "10"});
    REQUIRE(both.exitCode == kExitOk);
    CHECK(both.answer.at("result").at("sun").at("mode") == "time");
    CHECK(both.answer.at("result").at("sun").at("azimuth") == 10.0);
}

TEST_CASE("lighting set refuses bad values and changes nothing", "[cli][lighting]") {
    Sample sample("lighting-refusals");
    const auto before = plynth::cli::testing::readFile(sample.folder / "project.json");
    const auto refused = [&](std::vector<std::string> args, const std::string& code, int exit) {
        args.insert(args.begin(), {"lighting", "set"});
        const auto outcome = sample.run(args);
        INFO(outcome.text);
        CHECK(outcome.exitCode == exit);
        CHECK(errorCode(outcome) == code);
    };
    refused({"--time", "24"}, "invalid_value", kExitFailed);
    refused({"--time", "5"}, "invalid_value", kExitFailed);
    refused({"--latitude", "70"}, "invalid_value", kExitFailed);
    refused({"--north", "360"}, "invalid_value", kExitFailed);
    refused({"--azimuth", "360"}, "invalid_value", kExitFailed);
    refused({"--elevation", "1"}, "invalid_value", kExitFailed);
    refused({"--sun-strength", "11"}, "invalid_value", kExitFailed);
    refused({"--sky-strength", "-1"}, "invalid_value", kExitFailed);
    refused({"--sun", "maybe"}, "invalid_value", kExitFailed);
    refused({"--sky", "dim"}, "invalid_value", kExitFailed);
    refused({"--mode", "noon"}, "invalid_value", kExitFailed);
    refused({}, "bad_arguments", kExitBadArguments);
    refused({"--time", "9", "--azimuth", "90"}, "bad_arguments", kExitBadArguments);
    refused({"--time", "noon"}, "bad_arguments", kExitBadArguments);
    refused({"--bogus"}, "bad_arguments", kExitBadArguments);
    CHECK(plynth::cli::testing::readFile(sample.folder / "project.json") == before);
}

TEST_CASE("lighting set in direction mode may name a time the sun would be below the horizon", "[cli][lighting]") {
    Sample sample("lighting-night");
    const auto set = sample.run({"lighting", "set", "--mode", "direction", "--time", "2", "--elevation", "20"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("sun").at("time") == 2.0);
}

TEST_CASE("lighting show reads what lighting set saved", "[cli][lighting]") {
    Sample sample("lighting-lock");
    REQUIRE(sample.run({"lighting", "set", "--sky-strength", "3"}).exitCode == kExitOk);
    const auto shown = sample.run({"lighting", "show"});
    CHECK(shown.answer.at("result").at("sky").at("strength") == 3.0);
}
