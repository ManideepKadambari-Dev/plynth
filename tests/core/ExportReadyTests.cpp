#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/EditSession.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportReady.h>
#include <plynth/core/Library.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Settings.h>
#include <plynth/core/SetupCheck.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// Writes a file and gives it a write time this many seconds from now.
void writeAt(const fs::path& file, int seconds)
{
    plynth::test::writeBytes(file, "x");
    fs::last_write_time(file, fs::file_time_type::clock::now() + std::chrono::seconds(seconds));
}


}













TEST_CASE("a native build is enough to export, and a missing build is the only blocker", "[core][export][ready]") {
    plynth::test::TempDir tmp("ready-native");
    const fs::path folder = tmp.path() / "Project";
    fs::create_directories(folder / "build");
    const MachineSettings settings;

    const std::vector<ExportBlocker> none = exportBlockers(folder, settings);
    REQUIRE(none.size() == 1);
    CHECK(none.front().code == "no_build");

    plynth::test::writeBytes(folder / "build" / "building.glb", "glb");
    CHECK(exportBlockers(folder, settings).empty());
}
