#include "SchemaSupport.h"

#include <plynth/core/catalog/MaterialClass.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

using Words = std::vector<std::string>;

// The class of a name alone.
MaterialClass byName(const std::string& name)
{
    return guessMaterialClass(name, {}, {});
}

}

TEST_CASE("material classes have names, labels and a fixed order", "[core][materialclass]") {
    const auto all = allMaterialClasses();
    REQUIRE(all.size() == 13);
    REQUIRE(all.front() == MaterialClass::Metal);
    REQUIRE(all.back() == MaterialClass::Other);
    const std::vector<std::string> names = {"metal", "wood",  "stone",  "brick",  "concrete", "plaster", "ceramic",
                                            "glass", "fabric", "plastic", "ground", "light",    "other"};
    for (std::size_t i = 0; i < all.size(); ++i) {
        REQUIRE(materialClassName(all[i]) == names[i]);
        REQUIRE(materialClassFromName(names[i]) == all[i]);
        const std::string label(materialClassLabel(all[i]));
        REQUIRE_FALSE(label.empty());
        REQUIRE(std::isupper(static_cast<unsigned char>(label.front())));
        REQUIRE(std::tolower(static_cast<unsigned char>(label.front())) == names[i].front());
        REQUIRE(label.substr(1) == names[i].substr(1));
    }
    REQUIRE_FALSE(materialClassFromName("marble").has_value());
    REQUIRE_FALSE(materialClassFromName("Metal").has_value());
    REQUIRE_FALSE(materialClassFromName("").has_value());
}

TEST_CASE("every word of the class table gives its class", "[core][materialclass]") {
    struct Row {
        MaterialClass value;
        Words words;
    };
    const std::vector<Row> table = {
        {MaterialClass::Metal, {"metal", "steel", "iron", "aluminium", "aluminum", "brass", "copper", "chrome", "zinc", "bronze"}},
        {MaterialClass::Wood, {"wood", "wooden", "oak", "pine", "walnut", "timber", "plank", "planks", "boards", "birch", "maple", "teak", "bamboo"}},
        {MaterialClass::Stone, {"stone", "marble", "granite", "slate", "limestone", "sandstone", "pebble", "cobble"}},
        {MaterialClass::Brick, {"brick", "bricks"}},
        {MaterialClass::Concrete, {"concrete", "cement"}},
        {MaterialClass::Plaster, {"plaster", "paint", "painted", "render", "stucco"}},
        {MaterialClass::Ceramic, {"tile", "tiles", "ceramic", "porcelain", "clay", "terracotta"}},
        {MaterialClass::Glass, {"glass"}},
        {MaterialClass::Fabric, {"fabric", "cloth", "textile", "carpet", "rug", "leather", "velvet", "linen", "cotton", "wool"}},
        {MaterialClass::Plastic, {"plastic", "rubber", "vinyl"}},
        {MaterialClass::Ground, {"grass", "lawn", "soil", "dirt", "gravel", "mud", "sand", "ground"}},
    };
    for (const Row& row : table) {
        for (const std::string& word : row.words) {
            INFO(word);
            REQUIRE(byName(word) == row.value);
            REQUIRE(guessMaterialClass("", {word}, {}) == row.value);
            REQUIRE(guessMaterialClass("", {}, {word}) == row.value);
        }
    }
}

TEST_CASE("the guess ignores case and splits words", "[core][materialclass]") {
    REQUIRE(byName("Oak PLANKS") == MaterialClass::Wood);
    REQUIRE(byName("red_brick") == MaterialClass::Brick);
    REQUIRE(byName("roof-tiles") == MaterialClass::Ceramic);
    REQUIRE(byName("Brushed steel") == MaterialClass::Metal);
    REQUIRE(guessMaterialClass("", {"split_face", "rough-stone"}, {}) == MaterialClass::Stone);
    REQUIRE(byName("Oak_Planks.001") == MaterialClass::Wood);
}

TEST_CASE("the guess matches whole words only", "[core][materialclass]") {
    REQUIRE(byName("woodland") == MaterialClass::Other);
    REQUIRE(byName("brickwork") == MaterialClass::Other);
    REQUIRE(byName("glassy") == MaterialClass::Other);
    REQUIRE(byName("") == MaterialClass::Other);
    REQUIRE(byName("Mystery") == MaterialClass::Other);
    REQUIRE(guessMaterialClass("", {}, {}) == MaterialClass::Other);
}

TEST_CASE("among classes of one step the first in the order wins", "[core][materialclass]") {
    REQUIRE(byName("painted wood") == MaterialClass::Wood);
    REQUIRE(byName("sand render") == MaterialClass::Plaster);
    REQUIRE(byName("stone brick") == MaterialClass::Stone);
    REQUIRE(byName("glass tile") == MaterialClass::Ceramic);
    REQUIRE(byName("steel wood") == MaterialClass::Metal);
    REQUIRE(guessMaterialClass("", {"paint", "wood", "green"}, {}) == MaterialClass::Wood);
}

TEST_CASE("tags come first, then groups, then the name", "[core][materialclass]") {
    REQUIRE(guessMaterialClass("Oak planks", {"metal"}, {"glass"}) == MaterialClass::Metal);
    REQUIRE(guessMaterialClass("Oak planks", {"grey", "cast"}, {"glass"}) == MaterialClass::Glass);
    REQUIRE(guessMaterialClass("Oak planks", {"grey"}, {"floor", "wall"}) == MaterialClass::Wood);
    REQUIRE(guessMaterialClass("Oak planks", {}, {"metal", "wall"}) == MaterialClass::Metal);
    REQUIRE(guessMaterialClass("Mystery", {"grey"}, {"floor"}) == MaterialClass::Other);
}

TEST_CASE("neutral surface names give their class", "[core][materialclass]") {
    REQUIRE(neutralSurfaceClass("Glass") == MaterialClass::Glass);
    REQUIRE(neutralSurfaceClass("Handle") == MaterialClass::Metal);
    REQUIRE(neutralSurfaceClass("Light_Strip") == MaterialClass::Light);
    REQUIRE(neutralSurfaceClass("Light_Bulb") == MaterialClass::Light);
    REQUIRE(neutralSurfaceClass("Ground") == MaterialClass::Ground);
    REQUIRE(neutralSurfaceClass("Paving") == MaterialClass::Stone);
    REQUIRE(neutralSurfaceClass("Wall") == MaterialClass::Other);
    REQUIRE(neutralSurfaceClass("Frame") == MaterialClass::Other);
    REQUIRE(neutralSurfaceClass("") == MaterialClass::Other);
}

TEST_CASE("every sample material states the class its words give", "[core][materialclass][samples]") {
    const fs::path root = fs::path(PLYNTH_SAMPLES_DIR) / "materials";
    int seen = 0;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (!entry.is_directory()) continue;
        const fs::path file = entry.path() / "material.json";
        INFO(file.string());
        const nlohmann::json json = nlohmann::json::parse(plynth::test::readTextFile(file));
        REQUIRE(json.contains("class"));
        const auto stated = materialClassFromName(json["class"].get<std::string>());
        REQUIRE(stated.has_value());
        const Words tags = json["tags"].get<Words>();
        const Words groups = json["groups"].get<Words>();
        REQUIRE(guessMaterialClass(json["name"].get<std::string>(), tags, groups) == *stated);
        REQUIRE(plynth::test::schemaProblem("material-source.schema.json", json).empty());
        ++seen;
    }
    REQUIRE(seen == 14);
}
