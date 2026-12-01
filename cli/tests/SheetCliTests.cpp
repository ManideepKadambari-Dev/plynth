#include "SampleProject.h"

#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// The path of the nth file of an answer.
std::filesystem::path fileOf(const Outcome& outcome, std::size_t index = 0) {
    return plynth::pathFromUtf8(outcome.answer.at("result").at("files").at(index).at("file").get<std::string>());
}

}

TEST_CASE("export sheets writes a PDF of each floor and answers with its rooms", "[cli][export][sheets]") {
    Sample sample("sheets-default");
    sample.drawRoomSquare();
    const Outcome outcome = sample.run({"export", "sheets"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "export sheets");
    const auto& files = outcome.answer.at("result").at("files");
    REQUIRE(files.size() == 1);
    const auto& entry = files.at(0);
    CHECK(entry.at("floor") == "f1");
    CHECK(entry.at("format") == "pdf");
    CHECK(entry.at("paper") == "a3");
    CHECK(entry.at("scale").get<std::string>().rfind("1:", 0) == 0);
    CHECK(entry.at("dimensions").get<int>() == 2);
    REQUIRE(entry.at("rooms").size() == 1);
    CHECK(entry.at("rooms").at(0).at("id") == "r1");
    CHECK(entry.at("rooms").at(0).at("area").get<double>() == 14.44);
    CHECK(entry.at("total_area").get<double>() == 14.44);

    const std::filesystem::path file = fileOf(outcome);
    CHECK(file.parent_path() == sample.folder / "export" / "sheets");
    CHECK(file.extension() == ".pdf");
    REQUIRE(std::filesystem::exists(file));
    CHECK(entry.at("bytes").get<std::uint64_t>() == std::filesystem::file_size(file));
    const std::string bytes = readFile(file);
    CHECK(bytes.rfind("%PDF-1.4", 0) == 0);
    CHECK(bytes.find("14.44 m") != std::string::npos);
    CHECK_FALSE(outcome.answer.contains("warnings"));
    CHECK_FALSE(std::filesystem::exists(sample.folder / "build"));
}

TEST_CASE("export sheets takes a format, a floor, a paper and an output folder", "[cli][export][sheets]") {
    Sample sample("sheets-options");
    sample.drawRoomSquare();
    const Outcome outcome = sample.run({"export", "sheets", "--floor", "f1", "--format", "svg", "--paper", "a4", "--out", "plans-out", "--no-dimensions"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& entry = outcome.answer.at("result").at("files").at(0);
    CHECK(entry.at("paper") == "a4");
    CHECK(entry.at("dimensions").get<int>() == 0);
    const std::filesystem::path file = fileOf(outcome);
    CHECK(file.parent_path() == sample.folder / "plans-out");
    CHECK(file.extension() == ".svg");
    const std::string text = readFile(file);
    CHECK(text.find("<svg ") != std::string::npos);
    CHECK(text.find("14.44 m") != std::string::npos);
    CHECK(text.find("4.20 m") == std::string::npos);

    const Outcome named = sample.run({"export", "sheets", "--format", "svg", "--out", "mine/ground.svg"});
    REQUIRE(named.exitCode == kExitOk);
    CHECK(fileOf(named) == sample.folder / "mine" / "ground.svg");
    CHECK(std::filesystem::exists(sample.folder / "mine" / "ground.svg"));
}

TEST_CASE("export sheets refuses bad input and writes nothing", "[cli][export][sheets]") {
    Sample sample("sheets-refusals");
    sample.drawRoomSquare();

    const Outcome format = sample.run({"export", "sheets", "--format", "png"});
    CHECK(format.exitCode == kExitFailed);
    CHECK(errorCode(format) == "invalid_value");

    const Outcome floor = sample.run({"export", "sheets", "--floor", "f9"});
    CHECK(floor.exitCode == kExitFailed);
    CHECK(errorCode(floor) == "not_found");

    const Outcome paper = sample.run({"export", "sheets", "--paper", "a0"});
    CHECK(paper.exitCode == kExitFailed);
    CHECK(errorCode(paper) == "invalid_value");

    const Outcome inside = sample.run({"export", "sheets", "--out", "plans"});
    CHECK(inside.exitCode == kExitFailed);
    CHECK(errorCode(inside) == "invalid_value");

    const Outcome mismatch = sample.run({"export", "sheets", "--out", "x/plan.svg"});
    CHECK(mismatch.exitCode == kExitFailed);
    CHECK(errorCode(mismatch) == "invalid_value");

    const Outcome check = sample.run({"export", "sheets", "--check"});
    CHECK(check.exitCode == kExitBadArguments);
    CHECK(errorCode(check) == "bad_arguments");

    const Outcome stray = sample.run({"export", "--floor", "f1"});
    CHECK(stray.exitCode == kExitBadArguments);
    CHECK(errorCode(stray) == "bad_arguments");

    CHECK_FALSE(std::filesystem::exists(sample.folder / "export"));
    CHECK_FALSE(std::filesystem::exists(sample.folder / "x"));
}

TEST_CASE("export sheets refuses a floor with no walls", "[cli][export][sheets]") {
    Sample sample("sheets-empty");
    const Outcome outcome = sample.run({"export", "sheets"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "invalid_value");
    CHECK_FALSE(std::filesystem::exists(sample.folder / "export"));
}

TEST_CASE("export sheets works while a session is active and needs no build", "[cli][export][sheets]") {
    Sample sample("sheets-session");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"session", "begin"}).exitCode == kExitOk);
    const Outcome outcome = sample.run({"export", "sheets", "--format", "svg"});
    CHECK(outcome.exitCode == kExitOk);
    REQUIRE(sample.run({"session", "end"}).exitCode == kExitOk);
}
