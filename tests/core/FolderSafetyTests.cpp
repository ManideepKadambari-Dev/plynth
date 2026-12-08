#include "CatalogSupport.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/Library.h>

#include <catch2/catch_test_macros.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace plynth;
using plynth::test::TestLibrary;

namespace {

// A drive letter with nothing behind it, or an empty path when every letter is taken.
fs::path missingDrive()
{
    const DWORD used = GetLogicalDrives();
    for (int letter = 'Z'; letter >= 'D'; --letter) {
        if (used & (1u << (letter - 'A'))) continue;
        return fs::path(std::wstring{static_cast<wchar_t>(letter), L':', L'\\'});
    }
    return {};
}

}

TEST_CASE("a name that is not valid Unicode becomes text without an error", "[core][projectfiles]") {
    const fs::path odd(std::wstring{L'a', static_cast<wchar_t>(0xD800), L'b'});
    std::string text;
    REQUIRE_NOTHROW(text = pathToUtf8(odd));
    REQUIRE(text == "a\xEF\xBF\xBD" "b");
    REQUIRE(pathToUtf8(fs::path(L"C:\\Dir\\\u00fc.txt")) == "C:/Dir/\xC3\xBC.txt");
    REQUIRE(pathToUtf8(fs::path(L"\U0001F600")) == "\xF0\x9F\x98\x80");
}

TEST_CASE("a library folder with a name that is not valid Unicode still rescans", "[core][catalog][projectfiles]") {
    TestLibrary lib("folder-odd-name");
    lib.add("chair", "Chair");
    const fs::path odd = lib.paths.assetItems / fs::path(std::wstring{L'x', static_cast<wchar_t>(0xDC01)});
    REQUIRE(CreateDirectoryW(odd.c_str(), nullptr));
    RescanReport report;
    REQUIRE_NOTHROW(report = lib.catalog->rescan());
    REQUIRE(report.broken.size() == 1);
}

TEST_CASE("a rescan after the items folder went away does not throw", "[core][catalog]") {
    TestLibrary lib("folder-gone");
    lib.add("chair", "Chair");
    std::error_code ec;
    fs::remove_all(lib.paths.assetItems, ec);
    RescanReport report;
    REQUIRE_NOTHROW(report = lib.catalog->rescan());
    REQUIRE(report.removed == 1);
}

TEST_CASE("folders on a missing drive are not reachable and do not throw", "[core][catalog][projectfiles]") {
    const fs::path drive = missingDrive();
    if (drive.empty()) SKIP("every drive letter is in use");
    REQUIRE_NOTHROW(isProjectFolder(drive / "Projects" / "House"));
    REQUIRE_FALSE(isProjectFolder(drive / "Projects" / "House"));
    Status status;
    std::unique_ptr<AssetCatalog> catalog;
    REQUIRE_NOTHROW(catalog = AssetCatalog::open(libraryPaths(drive / "Library"), status));
    REQUIRE(catalog == nullptr);
    REQUIRE_FALSE(status.ok());
}
