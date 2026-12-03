#include <plynth/core/PathLength.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// A project folder path of exactly this many characters.
fs::path folderOfLength(std::size_t length)
{
    std::string text = "C:/";
    while (text.size() < length) text += 'a';
    return fs::path(text);
}

}

TEST_CASE("a short project folder passes the build and export path checks", "[paths]")
{
    const fs::path project = folderOfLength(40);
    CHECK(checkBuildPaths(project).ok());
    CHECK(checkExportPaths(project, project / "export", {"My_Flat_Furniture_Kitchen.fbx"}).ok());
}

TEST_CASE("a build folder that leaves room for the longest tail passes and one more character fails", "[paths]")
{
    const std::size_t buildPrefix = std::string("/build").size();
    const std::size_t edge = kMaxWritePath - longestBuildTail() - buildPrefix;
    CHECK(checkBuildPaths(folderOfLength(edge)).ok());
    CHECK(checkBuildPaths(folderOfLength(edge + 1)).code == ErrorCode::PathTooLong);
}

TEST_CASE("the refusal names the folder and the 260 character limit", "[paths]")
{
    const fs::path project = folderOfLength(250);
    const Status status = checkBuildPaths(project);
    REQUIRE(status.code == ErrorCode::PathTooLong);
    CHECK(status.message.find(project.generic_string()) != std::string::npos);
    CHECK(status.message.find("260") != std::string::npos);
    CHECK(errorCodeName(ErrorCode::PathTooLong) == "path_too_long");
}

TEST_CASE("a long group file name makes an export refuse sooner than the textures do", "[paths]")
{
    const fs::path project = folderOfLength(120);
    const fs::path exportDir = project / "export";
    CHECK(checkExportPaths(project, exportDir, {"a.fbx"}).ok());
    const std::string longName(200, 'n');
    CHECK(checkExportPaths(project, exportDir, {longName + ".fbx"}).code == ErrorCode::PathTooLong);
    CHECK(longestExportTail({longName}) > longestExportTail({}));
}

TEST_CASE("the longest build tail covers the preview texture copies", "[paths]")
{
    CHECK(longestBuildTail() >= std::string("/preview_textures/").size() + kShortestGeneratedStem);
}
