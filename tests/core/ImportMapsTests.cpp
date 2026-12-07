#include "../../core/src/catalog/MissingImages.h"

#include <plynth/core/catalog/AssetJobs.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace plynth;

TEST_CASE("a run that stopped for missing images gives their names", "[core][importmaps]")
{
    BlenderJobRun run;
    run.status = fail(ErrorCode::BlenderFailed, "Two images could not be found.");
    run.errorCode = "images_missing";
    run.result = nlohmann::ordered_json{
        {"error", {{"code", "images_missing"}, {"details", {{"images", {"9780143104919.jpg", "label.png"}}}}}}};
    std::vector<std::string> names;
    CHECK(missingimages::stoppedForImages(run, names));
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "9780143104919.jpg");
    CHECK(names[1] == "label.png");

    run.errorCode = "import_failed";
    names.clear();
    CHECK_FALSE(missingimages::stoppedForImages(run, names));
    CHECK(names.empty());
}

TEST_CASE("the stop message names the way to go on", "[core][importmaps]")
{
    const std::string message = missingimages::stopMessage("One image could not be found: a.jpg.");
    CHECK(message.find("a.jpg") != std::string::npos);
    CHECK(message.find("--allow-missing-images") != std::string::npos);
}

TEST_CASE("the images made neutral are read from the warnings once each", "[core][importmaps]")
{
    const std::vector<BlenderWarning> warnings{
        {"image_missing", "The image book.jpg of the material Cover could not be found, so a neutral colour is used instead."},
        {"image_missing", "The image book.jpg of the material Spine could not be found, so a neutral colour is used instead."},
        {"material_not_exact", "Cover is not exact as maps: anisotropy."},
        {"image_missing", "The image label.png of the material Label could not be found, so a neutral roughness is used instead."}};
    const std::vector<std::string> names = missingimages::madeNeutral(warnings);
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "book.jpg");
    CHECK(names[1] == "label.png");
}

TEST_CASE("the look check numbers are set", "[core][importmaps]")
{
    CHECK(kLookDifferenceLimit > 0.0);
    CHECK(kComparePictureName == "compare.png");
}
