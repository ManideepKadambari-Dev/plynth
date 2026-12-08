#include "TestSupport.h"

#include <plynth/core/CrashReport.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace plynth;

namespace {

// Writes a fake crash pair as the handler would name it.
void writeCrash(const fs::path& folder, const std::string& stem, bool dump = true)
{
    fs::create_directories(folder);
    std::ofstream(folder / (stem + ".txt")) << "Plynth app closed unexpectedly.";
    if (dump) std::ofstream(folder / (stem + ".dmp")) << "MDMP";
}

}

TEST_CASE("crash files are found newest first and once only", "[core][crash]") {
    test::TempDir tmp("crash-seen");
    test::ScopedEnv env("PLYNTH_CONFIG_DIR", pathToUtf8(tmp.path() / "config"));
    REQUIRE(crashFolder() == tmp.path() / "config" / "crashes");
    REQUIRE(unseenCrashes("app").empty());

    writeCrash(crashFolder(), "app-20261201-090000");
    writeCrash(crashFolder(), "app-20261208-140533", false);
    writeCrash(crashFolder(), "cli-20261209-100000");
    std::ofstream(crashFolder() / "notes.txt") << "not a crash";

    const std::vector<CrashRecord> app = unseenCrashes("app");
    REQUIRE(app.size() == 2);
    REQUIRE(app[0].when == "2026-12-08 14:05");
    REQUIRE(app[0].program == "app");
    REQUIRE(app[0].dump.empty());
    REQUIRE(app[0].text == crashFolder() / "app-20261208-140533.txt");
    REQUIRE(app[1].dump == crashFolder() / "app-20261201-090000.dmp");
    REQUIRE(unseenCrashes("cli").size() == 1);

    test::requireOk(markCrashSeen(app[0]));
    const std::vector<CrashRecord> after = unseenCrashes("app");
    REQUIRE(after.size() == 1);
    REQUIRE(after[0].when == "2026-12-01 09:00");
    REQUIRE(fs::exists(crashFolder() / "app-20261208-140533.txt"));
}

TEST_CASE("only the newest ten crashes are kept", "[core][crash]") {
    test::TempDir tmp("crash-keep");
    test::ScopedEnv env("PLYNTH_CONFIG_DIR", pathToUtf8(tmp.path() / "config"));
    for (int day = 10; day < 22; ++day) writeCrash(crashFolder(), "app-202612" + std::to_string(day) + "-120000");
    test::requireOk(markCrashSeen(CrashRecord{{}, crashFolder() / "app-20261210-120000.txt", "app", ""}));

    const std::vector<CrashRecord> kept = unseenCrashes("app");
    REQUIRE(kept.size() == static_cast<std::size_t>(kMaxCrashFiles));
    REQUIRE(kept.front().when == "2026-12-21 12:00");
    REQUIRE(kept.back().when == "2026-12-12 12:00");
    REQUIRE_FALSE(fs::exists(crashFolder() / "app-20261210-120000.txt"));
    REQUIRE_FALSE(fs::exists(crashFolder() / "app-20261210-120000.dmp"));
    REQUIRE_FALSE(fs::exists(crashFolder() / "app-20261210-120000.seen"));
    REQUIRE_FALSE(fs::exists(crashFolder() / "app-20261211-120000.txt"));
}

TEST_CASE("a crash with no files cannot be marked", "[core][crash]") {
    REQUIRE(markCrashSeen(CrashRecord{}).code == ErrorCode::NotFound);
}
