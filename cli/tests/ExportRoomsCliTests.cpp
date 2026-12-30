#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/ProjectFiles.h>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

namespace fs = std::filesystem;

using plynth::cli::kExitOk;
using plynth::cli::testing::Sample;

namespace {

struct SettingsReset {
    SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~SettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

}

TEST_CASE("export --split-interior cuts the building into outside and _Inside meshes natively", "[cli][export][zones][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-split");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto split = sample.run({"export", "--split-interior"});
    REQUIRE(split.exitCode == kExitOk);
    const auto& result = split.answer.at("result");
    REQUIRE(result.contains("interior_split"));
    CHECK(result.at("interior_split").at("inside_triangles").get<long long>() > 0);
    CHECK(result.at("interior_split").at("split_objects").get<long long>() >= 1);
    const auto plain = sample.run({"export"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("interior_split"));
}

TEST_CASE("export --exterior-only writes the outside only file and its data file natively", "[cli][export][zones][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-exterior");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto made = sample.run({"export", "--exterior-only"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& result = made.answer.at("result");
    REQUIRE(result.contains("exterior"));
    CHECK(fs::is_regular_file(plynth::pathFromUtf8(result.at("exterior").at("file").get<std::string>())));
    CHECK(fs::is_regular_file(plynth::pathFromUtf8(result.at("exterior").at("data").get<std::string>())));
    CHECK(result.at("exterior").at("triangles").get<long long>() > 0);
}

TEST_CASE("export --pack-orm and the budget work natively", "[cli][export][orm][nx339]") {
    SettingsReset reset;
    Sample sample("zones-cli-orm");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"build"}).exitCode == kExitOk);
    const auto packed = sample.run({"export", "--pack-orm"});
    REQUIRE(packed.exitCode == kExitOk);
    const auto& result = packed.answer.at("result");
    REQUIRE(result.contains("budget"));
    CHECK(result.at("budget").at("drawn_triangles").get<long long>() > 0);
    REQUIRE(result.contains("weight"));
    const auto performance = sample.run({"export", "performance"});
    REQUIRE(performance.exitCode == kExitOk);
    CHECK(performance.answer.at("result").at("building").at("draw_calls").get<long long>() > 0);
}
