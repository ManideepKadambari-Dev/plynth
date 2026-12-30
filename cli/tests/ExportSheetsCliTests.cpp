#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Sample;

namespace {

struct SettingsReset {
    SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

}

TEST_CASE("export --atlas, --trim-sheets and --bake-wear run natively and show in the budget", "[cli][export][sheets][nx339]") {
    SettingsReset reset;
    Sample sample("sheets-cli-all");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);

    const auto plain = sample.run({"export"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").at("budget").contains("sheets"));

    const auto all = sample.run({"export", "--atlas", "--trim-sheets", "--bake-wear"});
    REQUIRE(all.exitCode == kExitOk);
    const auto& result = all.answer.at("result");
    const auto& sheets = result.at("budget").at("sheets");
    CHECK(sheets.contains("atlas"));
    CHECK(sheets.contains("trim_sheet"));
    CHECK(sheets.at("bake_wear").at("layer") == "Plynth_Shape");
    CHECK(sheets.at("bake_wear").at("vertices").get<long long>() > 0);
    if (result.contains("format_notes")) CHECK(result.at("format_notes").empty());

    const auto one = sample.run({"export", "--bake-wear"});
    REQUIRE(one.exitCode == kExitOk);
    const auto& only = one.answer.at("result").at("budget").at("sheets");
    CHECK(only.contains("bake_wear"));
    CHECK_FALSE(only.contains("atlas"));
    CHECK_FALSE(only.contains("trim_sheet"));

    for (const char* flag : {"--atlas", "--trim-sheets", "--bake-wear"}) {
        const auto stray = sample.run({"export", "report", flag});
        CHECK(stray.exitCode == kExitBadArguments);
        CHECK(errorCode(stray) == "bad_arguments");
    }
}

TEST_CASE("the saved shared choices switch the atlas, trim sheets and wear on for every export", "[cli][export][sheets][nx339]") {
    SettingsReset reset;
    Sample sample("sheets-cli-saved");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    REQUIRE(sample.run({"export", "options", "set", "--atlas", "on", "--trim-sheets", "on", "--bake-wear", "on"}).exitCode == kExitOk);
    const auto saved = sample.run({"export"});
    REQUIRE(saved.exitCode == kExitOk);
    const auto& sheets = saved.answer.at("result").at("budget").at("sheets");
    CHECK(sheets.contains("atlas"));
    CHECK(sheets.contains("trim_sheet"));
    CHECK(sheets.contains("bake_wear"));
    REQUIRE(sample.run({"export", "options", "set", "--atlas", "off", "--trim-sheets", "off", "--bake-wear", "off"}).exitCode == kExitOk);
    const auto off = sample.run({"export"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK_FALSE(off.answer.at("result").at("budget").contains("sheets"));
}
