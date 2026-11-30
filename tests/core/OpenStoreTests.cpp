#include <plynth/core/catalog/Integrations.h>
#include <plynth/core/catalog/MaterialImporter.h>
#include <plynth/core/catalog/OpenStores.h>

#include "TestSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// Hand written answers in the shape of the two public services. No network is used.
const char* const kPolyInfo = R"({
  "name": "Rock Ground", "type": 1, "authors": {"Rob Tuytel": "All", "Another Maker": "Textures"},
  "categories": ["rock", "ground"], "tags": ["rocky", "Forest Floor", "!!"]
})";

const char* const kPolyFiles = R"({
  "Diffuse": {"1k": {"jpg": {"url": "https://dl.polyhaven.org/file/rock_1k_diff.jpg", "size": 1, "md5": "a"}},
              "2k": {"jpg": {"url": "https://dl.polyhaven.org/file/rock_2k_diff.jpg", "size": 1, "md5": "a"},
                     "png": {"url": "https://dl.polyhaven.org/file/rock_2k_diff.png", "size": 1, "md5": "a"}}},
  "nor_gl": {"2k": {"png": {"url": "https://dl.polyhaven.org/file/rock_2k_nor_gl.png", "size": 1, "md5": "a"}}},
  "nor_dx": {"2k": {"png": {"url": "https://dl.polyhaven.org/file/rock_2k_nor_dx.png", "size": 1, "md5": "a"}}},
  "Rough": {"1k": {"jpg": {"url": "https://dl.polyhaven.org/file/rock_1k_rough.jpg", "size": 1, "md5": "a"}}},
  "AO": {"2k": {"jpg": {"url": "https://dl.polyhaven.org/file/rock_2k_ao.jpg", "size": 1, "md5": "a"}}},
  "Displacement": {"2k": {"png": {"url": "https://dl.polyhaven.org/file/rock_2k_disp.png", "size": 1, "md5": "a"}}},
  "blend": {"2k": {"blend": {"url": "https://dl.polyhaven.org/file/rock_2k.blend", "size": 1, "md5": "a"}}}
})";

const char* const kAmbientAnswer = R"({
  "numberOfResults": 1,
  "foundAssets": [{
    "assetId": "PaintedPlaster017", "dataType": "Material", "tags": ["plaster", "Wall Paint", "painted"],
    "downloadFolders": {"default": {"downloadFiletypeCategories": {"zip": {"downloads": [
      {"fileName": "PaintedPlaster017_1K-JPG.zip", "attribute": "1K-JPG", "size": 1,
       "downloadLink": "https://ambientcg.com/get?file=PaintedPlaster017_1K-JPG.zip"},
      {"fileName": "PaintedPlaster017_2K-PNG.zip", "attribute": "2K-PNG", "size": 1,
       "downloadLink": "https://ambientcg.com/get?file=PaintedPlaster017_2K-PNG.zip"},
      {"fileName": "PaintedPlaster017_2K-JPG.zip", "attribute": "2K-JPG", "size": 1,
       "downloadLink": "https://ambientcg.com/get?file=PaintedPlaster017_2K-JPG.zip"},
      {"fileName": "PaintedPlaster017_4K-JPG.zip", "attribute": "4K-JPG", "size": 1,
       "downloadLink": "https://ambientcg.com/get?file=PaintedPlaster017_4K-JPG.zip"},
      {"fileName": "PaintedPlaster017_2K-JPG.usdc", "attribute": "2K-USD", "size": 1,
       "downloadLink": "https://ambientcg.com/get?file=PaintedPlaster017_2K-USD.zip"}
    ]}}}}
  }]
})";

// A transport that answers from a table and records every request.
struct FakeServer {
    std::map<std::string, std::string> texts;
    std::vector<std::string> requests;

    OpenStoreTransport transport()
    {
        OpenStoreTransport t;
        t.getText = [this](const std::string& url, std::string& body) {
            requests.push_back(url);
            const auto found = texts.find(url);
            if (found == texts.end()) return fail(ErrorCode::NetworkFailed, "The server answered 404.");
            body = found->second;
            return Status{};
        };
        t.getFile = [this](const std::string& url, const std::filesystem::path& file) {
            requests.push_back(url);
            std::ofstream(file, std::ios::binary) << "bytes of " << url;
            return Status{};
        };
        return t;
    }
};

std::string read(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}

TEST_CASE("Poly Haven addresses are read and others refused", "[core][openstores]") {
    for (const char* text : {"https://polyhaven.com/a/rock_ground", " https://www.polyhaven.com/a/rock_ground/ ",
                             "http://polyhaven.com/a/rock_ground?x=1#top", "polyhaven:rock_ground", "PolyHaven:rock_ground"}) {
        INFO(text);
        const OpenStoreAddress address = parsePolyHavenAddress(text);
        REQUIRE(address.status.ok());
        CHECK(address.id == "rock_ground");
    }
    CHECK(parsePolyHavenAddress("https://example.com/a/rock_ground").status.message == "This is not a Poly Haven address.");
    CHECK(parsePolyHavenAddress("https://user@polyhaven.com/a/rock").status.message == "This is not a Poly Haven address.");
    for (const char* text : {"https://polyhaven.com/", "https://polyhaven.com/textures", "polyhaven:", "polyhaven:Rock Ground",
                             "https://polyhaven.com/a/Rock../x"}) {
        INFO(text);
        const OpenStoreAddress address = parsePolyHavenAddress(text);
        CHECK_FALSE(address.status.ok());
        CHECK(address.id.empty());
    }
}

TEST_CASE("ambientCG addresses are read and others refused", "[core][openstores]") {
    for (const char* text : {"https://ambientcg.com/view?id=Rock030", "https://www.ambientcg.com/view?id=Rock030&x=1",
                             "ambientcg:Rock030", "https://ambientcg.com/view/?foo=1&id=Rock030"}) {
        INFO(text);
        const OpenStoreAddress address = parseAmbientCgAddress(text);
        REQUIRE(address.status.ok());
        CHECK(address.id == "Rock030");
    }
    CHECK(parseAmbientCgAddress("https://polyhaven.com/a/rock").status.message == "This is not an ambientCG address.");
    for (const char* text : {"https://ambientcg.com/list?id=Rock030", "https://ambientcg.com/view", "ambientcg:Rock 030", "ambientcg:"}) {
        INFO(text);
        CHECK_FALSE(parseAmbientCgAddress(text).status.ok());
    }
}

TEST_CASE("the options take a texture size and nothing else", "[core][openstores]") {
    OpenStoreOptions options;
    REQUIRE(openStoreOptionsFromJson(Json::object(), options).ok());
    CHECK(options.resolution == "2k");
    REQUIRE(openStoreOptionsFromJson(Json{{"resolution", "4k"}}, options).ok());
    CHECK(options.resolution == "4k");
    CHECK_FALSE(openStoreOptionsFromJson(Json{{"resolution", "16k"}}, options).ok());
    CHECK_FALSE(openStoreOptionsFromJson(Json{{"resolution", 2}}, options).ok());
    const Status unknown = openStoreOptionsFromJson(Json{{"colour", "x"}}, options);
    CHECK(unknown.message == "There is no option called colour.");
}

TEST_CASE("a Poly Haven answer gives the maps, name, author and tags", "[core][openstores]") {
    const PolyHavenMaterial m = readPolyHavenMaterial(Json::parse(kPolyInfo), Json::parse(kPolyFiles), "2k");
    plynth::test::requireOk(m.status);
    CHECK(m.name == "Rock Ground");
    CHECK(m.author == "Rob Tuytel, Another Maker");
    CHECK(m.tags == std::vector<std::string>{"forest-floor", "rocky"});
    CHECK(m.resolution == "2k");
    CHECK(m.normalConvention == "opengl");
    std::map<std::string, std::string> files;
    for (const OpenMapDownload& map : m.maps) files[map.channel] = map.file + " " + map.url;
    CHECK(files.size() == 4);
    CHECK(files.at("base_color") == "base_color.jpg https://dl.polyhaven.org/file/rock_2k_diff.jpg");
    CHECK(files.at("normal") == "normal.png https://dl.polyhaven.org/file/rock_2k_nor_gl.png");
    CHECK(files.at("occlusion") == "occlusion.jpg https://dl.polyhaven.org/file/rock_2k_ao.jpg");
    // Rough only has 1k, the closest smaller size.
    CHECK(files.at("roughness") == "roughness.jpg https://dl.polyhaven.org/file/rock_1k_rough.jpg");
    CHECK(files.count("metallic") == 0);
}

TEST_CASE("a Poly Haven size that is missing falls back to a neighbour", "[core][openstores]") {
    const PolyHavenMaterial big = readPolyHavenMaterial(Json::parse(kPolyInfo), Json::parse(kPolyFiles), "8k");
    plynth::test::requireOk(big.status);
    CHECK(big.resolution == "2k");
    const PolyHavenMaterial small = readPolyHavenMaterial(Json::parse(kPolyInfo), Json::parse(kPolyFiles), "1k");
    plynth::test::requireOk(small.status);
    CHECK(small.resolution == "1k");
}

TEST_CASE("a Poly Haven DirectX normal map is named as such", "[core][openstores]") {
    Json files = Json::parse(kPolyFiles);
    files.erase("nor_gl");
    const PolyHavenMaterial m = readPolyHavenMaterial(Json::parse(kPolyInfo), files, "2k");
    plynth::test::requireOk(m.status);
    CHECK(m.normalConvention == "directx");
    const Json source = makePolyHavenSourceJson(m);
    CHECK(source.at("format") == "plynth-material-source");
    CHECK(source.at("normal") == "directx");
    CHECK(source.at("maps").at("normal") == "normal.png");
    CHECK(source.at("name") == "Rock Ground");
}

TEST_CASE("a Poly Haven item that is not a material or has no color map is refused", "[core][openstores]") {
    Json info = Json::parse(kPolyInfo);
    info["type"] = 0;
    CHECK(readPolyHavenMaterial(info, Json::parse(kPolyFiles), "2k").status.message == "This Poly Haven item is a HDRI, not a material.");
    info["type"] = 2;
    CHECK(readPolyHavenMaterial(info, Json::parse(kPolyFiles), "2k").status.message == "This Poly Haven item is a model, not a material.");
    Json files = Json::parse(kPolyFiles);
    files.erase("Diffuse");
    CHECK_FALSE(readPolyHavenMaterial(Json::parse(kPolyInfo), files, "2k").status.ok());
    CHECK(readPolyHavenMaterial(Json::array(), Json::object(), "2k").status.code == ErrorCode::BadFile);
}

TEST_CASE("Poly Haven links off dl.polyhaven.org are never taken", "[core][openstores]") {
    Json files = Json::parse(kPolyFiles);
    files["Diffuse"]["2k"]["jpg"]["url"] = "https://evil.example/diff.jpg";
    files["Diffuse"]["2k"]["png"]["url"] = "http://dl.polyhaven.org/diff.png";
    const PolyHavenMaterial m = readPolyHavenMaterial(Json::parse(kPolyInfo), files, "2k");
    CHECK(m.status.ok());
    // 2k jpg is refused, so the base color is left out; the 1k jpg is not tried for it either.
    bool hasColor = false;
    for (const OpenMapDownload& map : m.maps) hasColor = hasColor || map.channel == "base_color";
    CHECK_FALSE(hasColor);
}

TEST_CASE("an ambientCG answer gives the zip of the size asked", "[core][openstores]") {
    const AmbientCgMaterial m = readAmbientCgMaterial(Json::parse(kAmbientAnswer), "PaintedPlaster017", "2k");
    plynth::test::requireOk(m.status);
    CHECK(m.name == "Painted Plaster 017");
    CHECK(m.tags == std::vector<std::string>{"painted", "plaster", "wall-paint"});
    CHECK(m.resolution == "2k");
    CHECK(m.file == "PaintedPlaster017_2K-JPG.zip");
    CHECK(m.url == "https://ambientcg.com/get?file=PaintedPlaster017_2K-JPG.zip");

    const AmbientCgMaterial big = readAmbientCgMaterial(Json::parse(kAmbientAnswer), "PaintedPlaster017", "8k");
    CHECK(big.resolution == "4k");
}

TEST_CASE("an ambientCG answer without the item or a usable zip is refused", "[core][openstores]") {
    CHECK(readAmbientCgMaterial(Json::parse(kAmbientAnswer), "Other001", "2k").status.message == "ambientCG has no material called Other001.");
    CHECK(readAmbientCgMaterial(Json{{"foundAssets", Json::array()}}, "Other001", "2k").status.code == ErrorCode::NotFound);
    CHECK(readAmbientCgMaterial(Json::object(), "X", "2k").status.code == ErrorCode::BadFile);
    Json hdri = Json::parse(kAmbientAnswer);
    hdri["foundAssets"][0]["dataType"] = "HDRI";
    CHECK(readAmbientCgMaterial(hdri, "PaintedPlaster017", "2k").status.code == ErrorCode::InvalidValue);
    Json foreign = Json::parse(kAmbientAnswer);
    for (auto& item : foreign["foundAssets"][0]["downloadFolders"]["default"]["downloadFiletypeCategories"]["zip"]["downloads"]) {
        item["downloadLink"] = "https://evil.example/x.zip";
    }
    CHECK(readAmbientCgMaterial(foreign, "PaintedPlaster017", "2k").status.code == ErrorCode::InvalidValue);
}

TEST_CASE("the two importers are registered, take only their own addresses and skip files", "[core][openstores]") {
    const MaterialImporter* poly = findMaterialImporter(kPolyHavenImporterId);
    const MaterialImporter* ambient = findMaterialImporter(kAmbientCgImporterId);
    REQUIRE(poly != nullptr);
    REQUIRE(ambient != nullptr);
    CHECK(poly->fileSuffixes().empty());
    ImportSource source;
    source.url = "https://polyhaven.com/a/rock_ground";
    CHECK(poly->score(source) == 30);
    CHECK(ambient->score(source) == 0);
    CHECK(pickMaterialImporter(source) == poly);
    source.url = "https://ambientcg.com/view?id=Rock030";
    CHECK(ambient->score(source) == 30);
    CHECK(pickMaterialImporter(source) == ambient);
    source.url.clear();
    source.file = "polyhaven.com/a/rock";
    CHECK(poly->score(source) == 0);
}

TEST_CASE("the integrations list the importers, sort after Fab and are never bundled", "[core][openstores]") {
    const Integration* poly = findIntegration("polyhaven");
    const Integration* ambient = findIntegration("ambientcg");
    REQUIRE(poly != nullptr);
    REQUIRE(ambient != nullptr);
    CHECK(poly->materialImporters() == std::vector<std::string>{"polyhaven"});
    CHECK(poly->assetImporters().empty());
    CHECK(poly->takesAddresses());
    CHECK(poly->order() > 30);
    CHECK(ambient->order() > poly->order());
    CHECK(poly->defaultOptions() == Json{{"resolution", "2k"}});
    CHECK(poly->checkOptions(Json{{"resolution", "4k"}}, OptionUse::Saved).ok());
    CHECK_FALSE(poly->checkOptions(Json{{"resolution", "4k"}}, OptionUse::Import).ok());
    CHECK_FALSE(poly->checkOptions(Json{{"resolution", "99k"}}, OptionUse::Saved).ok());
    CHECK(poly->optionFields().size() == 1);
    CHECK(poly->checkAddress("https://ambientcg.com/view?id=A1").message == "This is not a Poly Haven address.");
    CHECK(ambient->checkAddress("ambientcg:Rock030").ok());
    CHECK(isStoreSource("polyhaven"));
    CHECK(isStoreSource("ambientcg"));
    CHECK(integrationForImporter("polyhaven", true) == poly);
    CHECK(integrationImporter(*ambient, ImportSource{{}, "https://ambientcg.com/view?id=Rock030", Json::object(), false}, true) == "ambientcg");
}

TEST_CASE("planning a Poly Haven import downloads the maps and writes the source file", "[core][openstores]") {
    plynth::test::TempDir tmp("openstore-poly");
    FakeServer server;
    server.texts["https://api.polyhaven.com/info/rock_ground"] = kPolyInfo;
    server.texts["https://api.polyhaven.com/files/rock_ground"] = kPolyFiles;
    const ScopedOpenStoreTransport scoped(server.transport());

    ImportSource source;
    source.url = "https://polyhaven.com/a/rock_ground";
    source.options = Json{{"resolution", "2k"}};
    MaterialImportPlan plan;
    plynth::test::requireOk(findMaterialImporter("polyhaven")->plan(source, tmp.path(), plan));

    CHECK(plan.workerSource == kMaterialSourceTextureSet);
    CHECK(plan.sourceKind == "polyhaven");
    CHECK(plan.reference == "https://polyhaven.com/a/rock_ground");
    CHECK(plan.license == "cc0");
    CHECK(plan.author == "Rob Tuytel, Another Maker");
    CHECK(plan.defaultName == "Rock Ground");
    CHECK(plan.tags == std::vector<std::string>{"forest-floor", "rocky"});
    REQUIRE(plan.materialClass.has_value());
    CHECK(*plan.materialClass == MaterialClass::Ground);
    CHECK_FALSE(plan.originalIsZip);
    CHECK_FALSE(plan.fetch.has_value());
    CHECK(read(plan.path / "base_color.jpg") == "bytes of https://dl.polyhaven.org/file/rock_2k_diff.jpg");
    CHECK(std::filesystem::exists(plan.path / "normal.png"));
    const Json file = Json::parse(read(plan.path / "material.json"));
    CHECK(file.at("maps").at("roughness") == "roughness.jpg");
    CHECK(file.at("normal") == "opengl");
    REQUIRE(server.requests.size() == 2 + 4);
    CHECK(server.requests[0] == "https://api.polyhaven.com/info/rock_ground");
    for (const std::string& url : server.requests) CHECK(url.rfind("https://", 0) == 0);
}

TEST_CASE("planning an ambientCG import downloads the zip", "[core][openstores]") {
    plynth::test::TempDir tmp("openstore-ambient");
    FakeServer server;
    server.texts["https://ambientcg.com/api/v2/full_json?id=PaintedPlaster017&type=Material&include=downloadData,tagData"] =
        kAmbientAnswer;
    const ScopedOpenStoreTransport scoped(server.transport());

    ImportSource source;
    source.url = "ambientcg:PaintedPlaster017";
    MaterialImportPlan plan;
    plynth::test::requireOk(findMaterialImporter("ambientcg")->plan(source, tmp.path(), plan));

    CHECK(plan.workerSource == kMaterialSourceTextureSet);
    CHECK(plan.sourceKind == "ambientcg");
    CHECK(plan.reference == "https://ambientcg.com/view?id=PaintedPlaster017");
    CHECK(plan.license == "cc0");
    CHECK(plan.author == "ambientCG");
    CHECK(plan.defaultName == "Painted Plaster 017");
    REQUIRE(plan.materialClass.has_value());
    CHECK(*plan.materialClass == MaterialClass::Plaster);
    CHECK(plan.path.filename() == "PaintedPlaster017_2K-JPG.zip");
    CHECK(read(plan.path) == "bytes of https://ambientcg.com/get?file=PaintedPlaster017_2K-JPG.zip");
    CHECK(server.requests.size() == 2);
}

TEST_CASE("a service that fails or answers nonsense gives a plain failure and keeps no half import", "[core][openstores]") {
    plynth::test::TempDir tmp("openstore-fail");
    FakeServer server;
    const ScopedOpenStoreTransport scoped(server.transport());
    ImportSource source;
    source.url = "https://polyhaven.com/a/nothing_here";
    MaterialImportPlan plan;
    const Status missing = findMaterialImporter("polyhaven")->plan(source, tmp.path(), plan);
    CHECK(missing.code == ErrorCode::NetworkFailed);

    server.texts["https://api.polyhaven.com/info/nothing_here"] = "<html>";
    CHECK(findMaterialImporter("polyhaven")->plan(source, tmp.path(), plan).code == ErrorCode::NetworkFailed);

    source.url = "https://ambientcg.com/view?id=Missing001";
    server.texts["https://ambientcg.com/api/v2/full_json?id=Missing001&type=Material&include=downloadData,tagData"] =
        R"({"numberOfResults": 0, "foundAssets": []})";
    const Status none = findMaterialImporter("ambientcg")->plan(source, tmp.path(), plan);
    CHECK(none.code == ErrorCode::NotFound);

    ImportSource wrongOptions;
    wrongOptions.url = "https://polyhaven.com/a/rock_ground";
    wrongOptions.options = Json{{"resolution", "tiny"}};
    server.requests.clear();
    CHECK_FALSE(findMaterialImporter("polyhaven")->plan(wrongOptions, tmp.path(), plan).ok());
    CHECK(server.requests.empty());
}

TEST_CASE("the shipped hosts are only the two services", "[core][openstores]") {
    const auto& hosts = openStoreHosts();
    CHECK(hosts == std::vector<std::string>{"api.polyhaven.com", "dl.polyhaven.org", "ambientcg.com", "www.ambientcg.com",
                                                   "acg-download.struffelproductions.com"});
}
