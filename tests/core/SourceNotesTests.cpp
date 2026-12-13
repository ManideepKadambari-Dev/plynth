#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/LicenseReport.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetJobs.h>
#include <plynth/core/catalog/SourceNotes.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// What a model site writes about a model. The names are made up.
Json crateNotes()
{
    return Json{{"title", "Old Crate"},
                {"author", "Tessa Maker (https://models.example/tessa)"},
                {"license_text", "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)\nAuthor must be credited."},
                {"license_url", "http://creativecommons.org/licenses/by/4.0/"},
                {"source_url", "https://models.example/3d-models/old-crate-0123abcd"},
                {"file", "license.txt"}};
}

// A library, a fake Blender and an import context.
struct NotesFixture {
    explicit NotesFixture(const std::string& tag) : lib(tag)
    {
        exe = plynth::test::makeFakeBlender(lib.tmp.path() / "blender", "5.2.0", "");
        context.library = lib.paths;
        context.blender = inspectBlender(exe);
        context.run.scriptsFolder = plynth::test::makeFakeScripts(lib.tmp.path() / "scripts");
    }

    // A request for a file in the temporary folder. With notes, the fake Blender reports them as source_info.
    ImportRequest request(const std::string& name, const Json& notes = nullptr) const
    {
        const fs::path file = lib.tmp.path() / "in" / pathFromUtf8(name);
        plynth::test::writeBytes(file, "o");
        if (!notes.is_null()) plynth::test::writeBytes(fs::path(file) += ".source_info.json", notes.dump());
        ImportRequest r;
        r.source.file = file;
        return r;
    }

    // The info.json of an asset, read back.
    AssetInfo info(const std::string& id) const
    {
        const AssetInfoRead read = readAssetInfo(lib.paths.assetItems / pathFromUtf8(id) / "info.json", id);
        plynth::test::requireOk(read.status);
        return read.info;
    }

    // The params of the last cleanup job the fake Blender got.
    Json lastCleanup() const
    {
        std::ifstream in(exe.parent_path() / "fake_jobs.log");
        Json found;
        for (std::string line; std::getline(in, line);) {
            if (line.empty()) continue;
            const Json job = Json::parse(line);
            if (job["task"] == "cleanup_asset") found = job["params"];
        }
        return found;
    }

    plynth::test::TestLibrary lib;
    fs::path exe;
    ImportContext context;
};

// Checks a value against a published schema.
std::string schemaProblemOf(const char* schema, const Json& json)
{
    return plynth::test::schemaProblem(schema, nlohmann::json::parse(json.dump()));
}

}

TEST_CASE("a license text maps to a catalog id only when it is exactly that license", "[core][sourcenotes]") {
    const std::string by = "http://creativecommons.org/licenses/by/4.0/";
    CHECK(licenseIdFromSource("CC0", "") == "cc0");
    CHECK(licenseIdFromSource("CC0-1.0", "") == "cc0");
    CHECK(licenseIdFromSource("CC0 Public Domain", "") == "cc0");
    CHECK(licenseIdFromSource("Creative Commons Zero v1.0 Universal", "") == "cc0");
    CHECK(licenseIdFromSource("Creative Commons Zero", "") == "cc0");
    CHECK(licenseIdFromSource("", "https://creativecommons.org/publicdomain/zero/1.0/") == "cc0");
    CHECK(licenseIdFromSource("See https://creativecommons.org/publicdomain/zero/1.0/ for the terms", "") == "cc0");

    CHECK(licenseIdFromSource("CC-BY-4.0", "") == "cc_by_4");
    CHECK(licenseIdFromSource("CC BY 4.0", "") == "cc_by_4");
    CHECK(licenseIdFromSource("cc_by_4.0", "") == "cc_by_4");
    CHECK(licenseIdFromSource("CC Attribution", "") == "cc_by_4");
    CHECK(licenseIdFromSource("Creative Commons Attribution 4.0 International", "") == "cc_by_4");
    CHECK(licenseIdFromSource("CC-BY-4.0 (" + by + ")\nAuthor must be credited.", by) == "cc_by_4");
    CHECK(licenseIdFromSource("CC-BY-4.0 (" + by + ")", "") == "cc_by_4");
    CHECK(licenseIdFromSource("Some words", by) == "cc_by_4");

    CHECK(licenseIdFromSource("Standard", "") == "royalty_free");
    CHECK(licenseIdFromSource("Sketchfab Standard", "") == "royalty_free");
    CHECK(licenseIdFromSource("Royalty free", "") == "royalty_free");

    for (const char* other : {"CC-BY-SA-4.0", "CC-BY-NC-4.0", "CC-BY-ND-4.0", "CC-BY-NC-SA-4.0", "CC-BY-NC-ND-4.0",
                              "CC Attribution-NonCommercial", "CC Attribution-ShareAlike", "CC Attribution-NoDerivs",
                              "CC Attribution-NonCommercial-ShareAlike", "CC Attribution-NonCommercial-NoDerivs",
                              "CC-BY-3.0", "CC BY 2.0", "Editorial", "Public Domain", "MIT", "CC", "Free for my friends", ""}) {
        INFO(other);
        CHECK(licenseIdFromSource(other, "") == "");
    }
    CHECK(licenseIdFromSource("CC-BY-4.0", "http://creativecommons.org/licenses/by-nc/4.0/") == "");
    CHECK(licenseIdFromSource("", "http://creativecommons.org/licenses/by-sa/4.0/") == "");
    CHECK(licenseIdFromSource("", "http://creativecommons.org/licenses/by/3.0/") == "");
    CHECK(licenseIdFromSource("", "https://example.org/terms") == "");
}

TEST_CASE("an author from the source is cleaned, never dropped", "[core][sourcenotes]") {
    CHECK(authorFromSource("Tessa Maker (https://models.example/tessa)") == "Tessa Maker (https://models.example/tessa)");
    CHECK(authorFromSource("  Tessa\r\n\tMaker  ") == "Tessa Maker");
    CHECK(authorFromSource("") == "");
    const std::string longName(150, 'n');
    CHECK(authorFromSource(longName + " (https://models.example/n)") == std::string(kMaxAuthorLength, 'n'));
    const std::string longAddress = "Tessa Maker (https://models.example/" + std::string(150, 'a') + ")";
    CHECK(authorFromSource(longAddress) == "Tessa Maker");
    std::string umlauts;
    for (int i = 0; i < 130; ++i) umlauts += "\xC3\xBC";
    const std::string cut = authorFromSource(umlauts);
    CHECK(cut.size() == 2 * kMaxAuthorLength);
    plynth::test::requireOk(checkAuthor(cut));
    plynth::test::requireOk(checkAuthor(authorFromSource(longAddress)));
}

TEST_CASE("source notes round trip through info.json and validate", "[core][sourcenotes][assetinfo][schema]") {
    plynth::test::TempDir tmp("notes-info");
    AssetInfo info;
    info.id = "crate";
    info.name = "Crate";
    info.source.kind = "local_file";
    AssetSourceNotes notes;
    std::string badKey;
    std::string message;
    REQUIRE(sourceNotesFromJson(crateNotes(), notes, badKey, message));
    CHECK(notes.title == "Old Crate");
    CHECK(notes.file == "license.txt");
    CHECK_FALSE(notes.empty());
    CHECK(sourceNotesToJson(notes) == crateNotes());
    info.sourceNotes = notes;

    const fs::path file = tmp.path() / "crate" / "info.json";
    plynth::test::requireOk(writeAssetInfo(file, info));
    const nlohmann::json written = nlohmann::json::parse(plynth::test::readTextFile(file));
    CHECK(written.at("source_notes").at("license_url") == "http://creativecommons.org/licenses/by/4.0/");
    CHECK_FALSE(written.at("source_notes").contains("copyright"));
    CHECK(plynth::test::schemaProblem("asset-info.schema.json", written).empty());
    const AssetInfoRead read = readAssetInfo(file, "crate");
    plynth::test::requireOk(read.status);
    CHECK(read.info == info);

    info.sourceNotes.reset();
    plynth::test::requireOk(writeAssetInfo(file, info));
    CHECK_FALSE(nlohmann::json::parse(plynth::test::readTextFile(file)).contains("source_notes"));

    const auto readWith = [&](const nlohmann::json& value) {
        nlohmann::json json = written;
        json["source_notes"] = value;
        plynth::test::writeBytes(file, json.dump(2));
        return readAssetInfo(file, "crate").status;
    };
    Status bad = readWith({{"title", 7}});
    CHECK(bad.code == ErrorCode::BadFile);
    CHECK(bad.where == "/source_notes/title");
    bad = readWith({{"rating", "five"}});
    CHECK(bad.code == ErrorCode::BadFile);
    CHECK(bad.where == "/source_notes/rating");
    bad = readWith("text");
    CHECK(bad.code == ErrorCode::BadFile);
    CHECK(bad.where == "/source_notes");
    bad = readWith({{"license_text", std::string(kMaxSourceNoteLength + 1, 'x')}});
    CHECK(bad.code == ErrorCode::BadFile);
    plynth::test::requireOk(readWith({{"license_text", std::string(kMaxSourceNoteLength, 'x')}}));
    plynth::test::requireOk(readWith(nlohmann::json::object()));
}

TEST_CASE("an import fills the license and author from the source and keeps its words", "[core][import][sourcenotes]") {
    NotesFixture f("notes-import");
    const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, f.request("crate.glb", crateNotes()));
    plynth::test::requireOk(outcome.status);
    const AssetInfo info = f.info("crate");
    CHECK(info.license == "cc_by_4");
    CHECK(info.author == "Tessa Maker (https://models.example/tessa)");
    REQUIRE(info.sourceNotes.has_value());
    CHECK(sourceNotesToJson(*info.sourceNotes) == crateNotes());
    REQUIRE(outcome.sourceNotes.has_value());
    CHECK(*outcome.sourceNotes == *info.sourceNotes);
    CHECK(f.lib.catalog->asset("crate")->license == "cc_by_4");
    CHECK(plynth::test::schemaProblem("asset-info.schema.json",
                                      nlohmann::json::parse(plynth::test::readTextFile(f.lib.paths.assetItems / "crate" / "info.json")))
              .empty());

    const ImportOutcome plain = importAsset(*f.lib.catalog, f.context, f.request("box.glb"));
    plynth::test::requireOk(plain.status);
    CHECK_FALSE(plain.sourceNotes.has_value());
    CHECK_FALSE(f.info("box").sourceNotes.has_value());
    CHECK(f.info("box").license == "unknown");
}

TEST_CASE("a license the user gives wins over the source", "[core][import][sourcenotes]") {
    NotesFixture f("notes-user");
    ImportRequest request = f.request("crate.glb", crateNotes());
    request.license = "own_work";
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);
    const AssetInfo info = f.info("crate");
    CHECK(info.license == "own_work");
    REQUIRE(info.sourceNotes.has_value());
    CHECK(info.sourceNotes->licenseText == crateNotes()["license_text"].get<std::string>());

    ImportRequest unknown = f.request("lid.glb", crateNotes());
    unknown.license = "unknown";
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, unknown).status);
    CHECK(f.info("lid").license == "unknown");
}

TEST_CASE("a license with no catalog id stays unknown and is kept word for word", "[core][import][sourcenotes]") {
    NotesFixture f("notes-unknown");
    Json notes = crateNotes();
    notes["license_text"] = "CC-BY-NC-4.0 (http://creativecommons.org/licenses/by-nc/4.0/)";
    notes["license_url"] = "http://creativecommons.org/licenses/by-nc/4.0/";
    notes["author"] = "Tessa\nMaker";
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, f.request("crate.glb", notes)).status);
    const AssetInfo info = f.info("crate");
    CHECK(info.license == "unknown");
    CHECK(info.author == "Tessa Maker");
    REQUIRE(info.sourceNotes.has_value());
    CHECK(info.sourceNotes->licenseText == "CC-BY-NC-4.0 (http://creativecommons.org/licenses/by-nc/4.0/)");
    CHECK(info.sourceNotes->author == "Tessa\nMaker");

    Json longNotes = Json{{"license_text", std::string(kMaxSourceNoteLength + 50, 'x')}};
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, f.request("long.glb", longNotes)).status);
    CHECK(f.info("long").sourceNotes->licenseText == std::string(kMaxSourceNoteLength, 'x'));

    const ImportOutcome bad = importAsset(*f.lib.catalog, f.context, f.request("bad.glb", Json{{"title", 7}}));
    CHECK(bad.status.code == ErrorCode::BlenderFailed);
    CHECK_FALSE(f.lib.catalog->asset("bad").has_value());
}

TEST_CASE("cleaning an asset again keeps its source notes", "[core][import][sourcenotes]") {
    NotesFixture f("notes-again");
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, f.request("crate.glb", crateNotes())).status);
    plynth::test::requireOk(reorientAsset(*f.lib.catalog, f.context, "crate", 90, 0, 0).status);
    const AssetInfo info = f.info("crate");
    REQUIRE(info.sourceNotes.has_value());
    CHECK(sourceNotesToJson(*info.sourceNotes) == crateNotes());
    CHECK(info.license == "cc_by_4");
}

TEST_CASE("only a folder the user picked is searched for a license file", "[core][import][sourcenotes][schema]") {
    NotesFixture f("notes-folder");
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, f.request("crate.obj")).status);
    CHECK_FALSE(f.lastCleanup().contains("source_folder"));

    const fs::path folder = f.lib.tmp.path() / "in" / "Barrel";
    plynth::test::writeBytes(folder / "barrel.obj", "o");
    ImportRequest request;
    request.source.file = folder;
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);
    CHECK(fs::equivalent(pathFromUtf8(f.lastCleanup()["source_folder"].get<std::string>()), folder));

    CleanupJob cleanup;
    cleanup.sourceFile = folder / "barrel.obj";
    cleanup.format = "obj";
    cleanup.assetId = "barrel";
    cleanup.outputFolder = f.lib.tmp.path() / "item";
    cleanup.sourceFolder = folder;
    const Json job = makeCleanupJob(cleanup, "barrel-1a2b3c4d", f.lib.tmp.path() / "result.json");
    CHECK(job["params"]["source_folder"] == pathToUtf8(folder));
    CHECK(schemaProblemOf("blender-job.schema.json", job).empty());
}

TEST_CASE("the license report prints the source's own words", "[core][licenses][sourcenotes][schema]") {
    AssetSourceNotes notes;
    std::string badKey;
    std::string message;
    REQUIRE(sourceNotesFromJson(crateNotes(), notes, badKey, message));
    LicensedItem crate;
    crate.id = "crate";
    crate.name = "Crate";
    crate.sourceKind = "local_file";
    crate.sourceReference = "crate.glb";
    crate.author = "Tessa Maker";
    crate.license = {"cc_by_4", "CC BY 4.0", "https://creativecommons.org/licenses/by/4.0/", true};
    crate.sourceNotes = notes;
    LicensedItem box = crate;
    box.id = "box";
    box.sourceNotes.reset();

    const LicenseReport report = makeLicenseReport("Demo", "abc", {crate, box});
    const Json json = licenseReportToJson(report);
    CHECK(schemaProblemOf("license-report.schema.json", json).empty());
    CHECK_FALSE(json["items"][0].contains("source_notes"));
    CHECK(json["items"][1]["source_notes"] == crateNotes());

    const std::string text = licenseReportText(report);
    CHECK(text.find("    From the source's own files (license.txt):\n") != std::string::npos);
    CHECK(text.find("      Title: Old Crate\n") != std::string::npos);
    CHECK(text.find("      Author: Tessa Maker (https://models.example/tessa)\n") != std::string::npos);
    CHECK(text.find("      License: CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)\n        Author must be credited.\n") !=
          std::string::npos);
    CHECK(text.find("      Source address: https://models.example/3d-models/old-crate-0123abcd\n") != std::string::npos);
    CHECK(text.find("Copyright") == std::string::npos);
}
