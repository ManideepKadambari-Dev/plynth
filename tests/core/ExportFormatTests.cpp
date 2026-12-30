#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

TEST_CASE("FBX and GLB are registered export formats", "[core][exportformat]")
{
    const ExportFormat* fbx = findExportFormat(kFbxFormatId);
    const ExportFormat* glb = findExportFormat(kGlbFormatId);
    REQUIRE(fbx);
    REQUIRE(glb);
    CHECK(fbx->extension() == ".fbx");
    CHECK(glb->extension() == ".glb");
    CHECK(fbx->canEmbed());
    CHECK_FALSE(fbx->alwaysEmbeds());
    CHECK(glb->alwaysEmbeds());
    CHECK(fbx->readerNotes(false).size() == 3);
    CHECK(fbx->readerNotes(true).front().find("inside") != std::string::npos);
    CHECK(exportFileInFormat("Square_Walls.fbx", *glb) == "Square_Walls.glb");
    CHECK(findExportFormat("obj") == nullptr);
}






