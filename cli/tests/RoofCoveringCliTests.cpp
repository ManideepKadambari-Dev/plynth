#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>

#include <string>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

TEST_CASE("roof coverings lists thatch", "[cli][thatch]") {
    const auto answer = runChecked({"roof", "coverings"});
    REQUIRE(answer.exitCode == kExitOk);
    bool thatch = false;
    for (const auto& covering : answer.answer.at("result").at("coverings")) {
        if (covering.at("id") == "thatch") {
            thatch = true;
            CHECK(covering.at("name") == "Thatch");
        }
    }
    CHECK(thatch);
}

TEST_CASE("roof covering puts thatch on the default and takes it off", "[cli][thatch]") {
    Sample sample("roof-thatch-default");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"roof", "set", "default", "--type", "gable", "--pitch", "45"}).exitCode == kExitOk);

    const auto on = sample.run({"roof", "covering", "default", "--type", "thatch", "--thickness", "0.4",
                                "--rounding", "0.2"});
    REQUIRE(on.exitCode == kExitOk);
    const auto& covering = on.answer.at("result").at("covering");
    CHECK(on.answer.at("result").at("target") == "default");
    CHECK(covering.at("type") == "thatch");
    CHECK(covering.at("thickness") == 0.4);
    CHECK(covering.at("rounding") == 0.2);
    CHECK(covering.at("material").is_null());

    const auto thicker = sample.run({"roof", "covering", "default", "--thickness", "0.5"});
    REQUIRE(thicker.exitCode == kExitOk);
    CHECK(thicker.answer.at("result").at("covering").at("thickness") == 0.5);
    CHECK(thicker.answer.at("result").at("covering").at("rounding") == 0.2);

    const auto off = sample.run({"roof", "covering", "default", "--type", "none"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("covering").is_null());
}

TEST_CASE("roof covering at a point adds a section entry with the covering", "[cli][thatch]") {
    Sample sample("roof-thatch-section");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"roof", "set", "default", "--type", "cone", "--pitch", "40"}).exitCode == kExitOk);

    const auto added = sample.run({"roof", "covering", "--at", "3,5", "--type", "thatch"});
    REQUIRE(added.exitCode == kExitOk);
    const std::string entry = added.answer.at("result").at("target").get<std::string>();
    CHECK(entry.rfind("rf", 0) == 0);
    CHECK(added.answer.at("result").at("covering").at("type") == "thatch");

    const auto changed = sample.run({"roof", "covering", entry, "--rounding", "0.1"});
    REQUIRE(changed.exitCode == kExitOk);
    CHECK(changed.answer.at("result").at("covering").at("rounding") == 0.1);

    const auto list = sample.run({"roof", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("sections").at(0).at("type_built") == "cone");
    CHECK(list.answer.at("result").at("sections").at(0).at("settings").at("covering").at("rounding") == 0.1);
    CHECK_FALSE(list.answer.at("result").at("default").contains("covering"));
}

TEST_CASE("roof covering refuses bad values and unknown coverings", "[cli][thatch]") {
    Sample sample("roof-thatch-refused");
    sample.drawRoomSquare();

    const auto nothing = sample.run({"roof", "covering", "default"});
    CHECK(nothing.exitCode == kExitBadArguments);

    const auto mixed = sample.run({"roof", "covering", "default", "--type", "none", "--thickness", "0.3"});
    CHECK(mixed.exitCode == kExitBadArguments);

    const auto unknown = sample.run({"roof", "covering", "default", "--type", "reed_bundles"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "invalid_value");

    const auto thin = sample.run({"roof", "covering", "default", "--type", "thatch", "--thickness", "0.01"});
    CHECK(thin.exitCode == kExitFailed);
    CHECK(errorCode(thin) == "invalid_value");

    const auto round = sample.run({"roof", "covering", "default", "--type", "thatch", "--thickness", "0.2",
                                   "--rounding", "0.3"});
    CHECK(round.exitCode == kExitFailed);

    const auto missing = sample.run({"roof", "covering", "rf9", "--type", "thatch"});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
}

TEST_CASE("roof set takes the cone type", "[cli][cone]") {
    Sample sample("roof-cone");
    sample.drawRoomSquare();
    const auto cone = sample.run({"roof", "set", "--at", "3,5", "--type", "cone", "--pitch", "50"});
    REQUIRE(cone.exitCode == kExitOk);
    CHECK(cone.answer.at("result").at("type_built") == "cone");
}
