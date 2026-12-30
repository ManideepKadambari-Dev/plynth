#include "plynth/core/catalog/MaterialClass.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>

namespace plynth {

namespace {

struct WordRow {
    MaterialClass value;
    std::string_view name;
    std::string_view label;
    std::vector<std::string_view> words;
};

// Every class with its names and the words that point to it, in the order a tie is settled by.
const std::vector<WordRow>& rows()
{
    static const std::vector<WordRow> table = {
        {MaterialClass::Metal, "metal", "Metal",
         {"metal", "steel", "iron", "aluminium", "aluminum", "brass", "copper", "chrome", "zinc", "bronze"}},
        {MaterialClass::Wood, "wood", "Wood",
         {"wood", "wooden", "oak", "pine", "walnut", "timber", "plank", "planks", "boards", "birch", "maple", "teak", "bamboo"}},
        {MaterialClass::Stone, "stone", "Stone",
         {"stone", "marble", "granite", "slate", "limestone", "sandstone", "pebble", "cobble"}},
        {MaterialClass::Brick, "brick", "Brick", {"brick", "bricks"}},
        {MaterialClass::Concrete, "concrete", "Concrete", {"concrete", "cement"}},
        {MaterialClass::Plaster, "plaster", "Plaster", {"plaster", "paint", "painted", "render", "stucco"}},
        {MaterialClass::Ceramic, "ceramic", "Ceramic", {"tile", "tiles", "ceramic", "porcelain", "clay", "terracotta"}},
        {MaterialClass::Glass, "glass", "Glass", {"glass"}},
        {MaterialClass::Fabric, "fabric", "Fabric",
         {"fabric", "cloth", "textile", "carpet", "rug", "leather", "velvet", "linen", "cotton", "wool"}},
        {MaterialClass::Plastic, "plastic", "Plastic", {"plastic", "rubber", "vinyl"}},
        {MaterialClass::Ground, "ground", "Ground", {"grass", "lawn", "soil", "dirt", "gravel", "mud", "sand", "ground"}},
        {MaterialClass::Light, "light", "Light", {}},
        {MaterialClass::Other, "other", "Other", {}},
    };
    return table;
}

// The lower case words of a text, split on anything that is not a letter or a digit.
std::vector<std::string> wordsOf(std::string_view text)
{
    std::vector<std::string> out;
    std::string current;
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (std::isalnum(c)) {
            current.push_back(static_cast<char>(std::tolower(c)));
        } else if (!current.empty()) {
            out.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty()) out.push_back(std::move(current));
    return out;
}

// The first class, in table order, that one of the words points to.
std::optional<MaterialClass> classOfWords(const std::vector<std::string>& words)
{
    for (const WordRow& row : rows()) {
        for (const std::string_view word : row.words) {
            if (std::find(words.begin(), words.end(), word) != words.end()) return row.value;
        }
    }
    return std::nullopt;
}

// All the words of a list of texts.
std::vector<std::string> wordsOfAll(const std::vector<std::string>& texts)
{
    std::vector<std::string> out;
    for (const std::string& text : texts) {
        std::vector<std::string> words = wordsOf(text);
        out.insert(out.end(), std::make_move_iterator(words.begin()), std::make_move_iterator(words.end()));
    }
    return out;
}

}

// Every class in order.
std::span<const MaterialClass> allMaterialClasses()
{
    static const std::array<MaterialClass, 13> all = {
        MaterialClass::Metal,  MaterialClass::Wood,    MaterialClass::Stone,   MaterialClass::Brick,   MaterialClass::Concrete,
        MaterialClass::Plaster, MaterialClass::Ceramic, MaterialClass::Glass,  MaterialClass::Fabric,  MaterialClass::Plastic,
        MaterialClass::Ground, MaterialClass::Light,   MaterialClass::Other};
    return all;
}

// The name used in files and answers.
std::string_view materialClassName(MaterialClass value)
{
    for (const WordRow& row : rows()) {
        if (row.value == value) return row.name;
    }
    return {};
}

// The class of a name.
std::optional<MaterialClass> materialClassFromName(std::string_view name)
{
    for (const WordRow& row : rows()) {
        if (row.name == name) return row.value;
    }
    return std::nullopt;
}

// The name for people and engine asset names.
std::string_view materialClassLabel(MaterialClass value)
{
    for (const WordRow& row : rows()) {
        if (row.value == value) return row.label;
    }
    return {};
}

// Works out a class from the tags, then the groups, then the name.
MaterialClass guessMaterialClass(std::string_view name, const std::vector<std::string>& tags,
                                 const std::vector<std::string>& groups)
{
    if (const auto found = classOfWords(wordsOfAll(tags))) return *found;
    if (const auto found = classOfWords(wordsOfAll(groups))) return *found;
    if (const auto found = classOfWords(wordsOf(name))) return *found;
    return MaterialClass::Other;
}

// The class of a neutral look by its surface name.
MaterialClass neutralSurfaceClass(std::string_view surface)
{
    std::string lower(surface);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "glass") return MaterialClass::Glass;
    if (lower == "handle") return MaterialClass::Metal;
    if (lower == "light_strip" || lower == "light_bulb") return MaterialClass::Light;
    if (lower == "ground") return MaterialClass::Ground;
    if (lower == "paving") return MaterialClass::Stone;
    return MaterialClass::Other;
}

}
