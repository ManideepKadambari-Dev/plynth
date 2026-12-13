#include "plynth/core/catalog/SourceNotes.h"

#include "plynth/core/catalog/AssetInfo.h"

#include <array>
#include <cctype>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// The JSON key of each note and the field it fills.
const std::array<std::pair<const char*, std::string AssetSourceNotes::*>, 7>& noteFields()
{
    static const std::array<std::pair<const char*, std::string AssetSourceNotes::*>, 7> fields = {{
        {"title", &AssetSourceNotes::title},
        {"author", &AssetSourceNotes::author},
        {"license_text", &AssetSourceNotes::licenseText},
        {"license_url", &AssetSourceNotes::licenseUrl},
        {"source_url", &AssetSourceNotes::sourceUrl},
        {"copyright", &AssetSourceNotes::copyright},
        {"file", &AssetSourceNotes::file},
    }};
    return fields;
}

// Counts characters in UTF-8 text, not bytes.
std::size_t characterCount(std::string_view text)
{
    std::size_t n = 0;
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
    }
    return n;
}

// The first characters of UTF-8 text, never cut inside one.
std::string firstCharacters(std::string_view text, std::size_t limit)
{
    std::size_t n = 0;
    std::size_t end = 0;
    while (end < text.size()) {
        if ((static_cast<unsigned char>(text[end]) & 0xC0) != 0x80) {
            if (n == limit) break;
            ++n;
        }
        ++end;
    }
    return std::string(text.substr(0, end));
}

// Text without spaces at its ends.
std::string trimmed(std::string_view text)
{
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return std::string(text);
}

// Lower case words of a license name joined by "-": letters and digits stay, a dot stays inside a number, and
// every other run of characters becomes one "-". Text from the first bracket on is left out.
std::string licenseWords(std::string_view text)
{
    if (const std::size_t line = text.find('\n'); line != std::string_view::npos) text = text.substr(0, line);
    if (const std::size_t bracket = text.find('('); bracket != std::string_view::npos) text = text.substr(0, bracket);
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool dotInNumber = c == '.' && i > 0 && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i - 1])) &&
                                 std::isdigit(static_cast<unsigned char>(text[i + 1]));
        if (std::isalnum(c) || dotInNumber) {
            out += static_cast<char>(std::tolower(c));
        } else if (!out.empty() && out.back() != '-') {
            out += '-';
        }
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

// The words of a joined name.
std::vector<std::string> splitWords(const std::string& joined)
{
    std::vector<std::string> words;
    std::size_t start = 0;
    while (start <= joined.size()) {
        std::size_t end = joined.find('-', start);
        if (end == std::string::npos) end = joined.size();
        if (end > start) words.push_back(joined.substr(start, end - start));
        start = end + 1;
    }
    return words;
}

// Says whether a word is a version number such as 4.0 or 3.
bool isVersion(const std::string& word)
{
    if (word.empty() || !std::isdigit(static_cast<unsigned char>(word.front()))) return false;
    for (const char c : word) {
        if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') return false;
    }
    return true;
}

// The id for a Creative Commons license given its parts: "by", its other conditions and its version.
std::string creativeCommonsId(bool attribution, bool otherConditions, const std::string& version)
{
    if (!attribution || otherConditions) return {};
    if (version.empty() || version == "4.0" || version == "4") return "cc_by_4";
    return {};
}

// Reads a Creative Commons address. found says whether the text held one at all.
std::string idFromAddress(std::string_view address, bool& found)
{
    std::string lower;
    for (const char c : address) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::size_t site = lower.find("creativecommons.org/");
    found = site != std::string::npos;
    if (!found) return {};
    const std::string path = lower.substr(site + 20);
    if (path.rfind("publicdomain/zero", 0) == 0) return "cc0";
    if (path.rfind("licenses/", 0) != 0) return {};
    const std::string rest = path.substr(9);
    const std::size_t slash = rest.find('/');
    const std::string code = rest.substr(0, slash);
    std::string version;
    if (slash != std::string::npos) {
        const std::size_t next = rest.find('/', slash + 1);
        version = rest.substr(slash + 1, next == std::string::npos ? std::string::npos : next - slash - 1);
    }
    if (version.empty()) return {};
    return creativeCommonsId(code == "by", code != "by", version);
}

// Reads a license name.
std::string idFromName(std::string_view text)
{
    const std::string joined = licenseWords(text);
    if (joined == "standard" || joined == "sketchfab-standard" || joined == "standard-license" ||
        joined == "sketchfab-standard-license" || joined == "royalty-free" || joined == "royalty-free-license") {
        return "royalty_free";
    }
    std::vector<std::string> words = splitWords(joined);
    if (words.size() >= 2 && words[0] == "creative" && words[1] == "commons") {
        words.erase(words.begin());
        words[0] = "cc";
    }
    if (words.empty()) return {};
    if (words[0] == "cc0" || (words.size() >= 2 && words[0] == "cc" && (words[1] == "0" || words[1] == "zero"))) return "cc0";
    if (words[0] != "cc" || words.size() < 2) return {};
    bool attribution = false;
    bool other = false;
    std::string version;
    for (std::size_t i = 1; i < words.size(); ++i) {
        const std::string& word = words[i];
        if (word == "by" || word == "attribution") {
            attribution = true;
        } else if (word == "nc" || word == "sa" || word == "nd" || word == "noncommercial" || word == "non" ||
                   word == "sharealike" || word == "share" || word == "noderivatives" || word == "noderivs" || word == "no") {
            other = true;
        } else if (isVersion(word) && version.empty()) {
            version = word;
        } else if (word != "international" && word != "license" && word != "licence" && word != "unported" &&
                   word != "generic" && word != "commercial" && word != "alike" && word != "derivatives" &&
                   word != "derivs") {
            return {};
        }
    }
    return creativeCommonsId(attribution, other, version);
}

}

// Says whether the notes hold anything besides the file name.
bool AssetSourceNotes::empty() const
{
    return title.empty() && author.empty() && licenseText.empty() && licenseUrl.empty() && sourceUrl.empty() &&
           copyright.empty();
}

// Writes the notes with only the keys that are set.
Json sourceNotesToJson(const AssetSourceNotes& notes)
{
    Json json = Json::object();
    for (const auto& [key, field] : noteFields()) {
        if (!(notes.*field).empty()) json[key] = notes.*field;
    }
    return json;
}

// Reads the notes and checks every value.
bool sourceNotesFromJson(const Json& json, AssetSourceNotes& out, std::string& badKey, std::string& message, bool clip)
{
    badKey.clear();
    if (!json.is_object()) {
        message = "Must be an object.";
        return false;
    }
    AssetSourceNotes notes;
    for (const auto& [key, value] : json.items()) {
        std::string AssetSourceNotes::* field = nullptr;
        for (const auto& [name, member] : noteFields()) {
            if (key == name) field = member;
        }
        badKey = key;
        if (!field) {
            message = "Unknown field \"" + key + "\".";
            return false;
        }
        if (!value.is_string()) {
            message = "Must be text.";
            return false;
        }
        notes.*field = value.get<std::string>();
        if (clip && characterCount(notes.*field) > kMaxSourceNoteLength) {
            notes.*field = firstCharacters(notes.*field, kMaxSourceNoteLength);
        }
        if (characterCount(notes.*field) > kMaxSourceNoteLength) {
            message = "Must be at most " + std::to_string(kMaxSourceNoteLength) + " characters.";
            return false;
        }
    }
    badKey.clear();
    out = std::move(notes);
    return true;
}

// Maps a license text and address to a catalog license id.
std::string licenseIdFromSource(std::string_view text, std::string_view url)
{
    bool found = false;
    std::string id = idFromAddress(url, found);
    if (found) return id;
    id = idFromAddress(text, found);
    if (found) return id;
    return idFromName(text);
}

// Makes an author the catalog accepts from the source's words.
std::string authorFromSource(std::string_view raw)
{
    std::string text;
    for (const char c : raw) {
        const bool control = static_cast<unsigned char>(c) < 0x20 || c == 0x7f;
        if (control || c == ' ') {
            if (!text.empty() && text.back() != ' ') text += ' ';
        } else {
            text += c;
        }
    }
    text = trimmed(text);
    if (characterCount(text) > kMaxAuthorLength) {
        if (const std::size_t bracket = text.find(" (http"); bracket != std::string::npos) text = trimmed(text.substr(0, bracket));
    }
    if (characterCount(text) > kMaxAuthorLength) text = trimmed(firstCharacters(text, kMaxAuthorLength));
    return text;
}

}
