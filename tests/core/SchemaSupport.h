#pragma once

#include <nlohmann/json-schema.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>

namespace plynth::test {

// Reads a whole file as text. Empty when it cannot be opened.
inline std::string readTextFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

// A saved plan text without the rooms' "dressing" lines, as plan format 17 (0.6.0, set dressing removed) saves it.
inline std::string withoutRoomDressing(const std::string& text)
{
    const std::string last = std::regex_replace(text, std::regex(",(\r?\n)[ ]*\"dressing\": (true|false)(\r?\n)"), "$3");
    return std::regex_replace(last, std::regex("(\r?\n)[ ]*\"dressing\": (true|false),(\r?\n)"), "$3");
}

// Checks JSON against one of the published schema files in schema/. Returns an empty string when it
// passes, otherwise the validator's complaint.
inline std::string schemaProblem(const std::string& schemaFile, const nlohmann::json& instance)
{
    const std::filesystem::path path = std::filesystem::path(PLYNTH_SCHEMA_DIR) / schemaFile;
    const std::string text = readTextFile(path);
    if (text.empty()) return "could not read " + path.string();
    // A reference to another published schema by its urn:plynth:schema:<name>:<n> id reads schema/<name>.schema.json.
    const auto loader = [](const nlohmann::json_uri& uri, nlohmann::json& schema) {
        const std::string id = uri.url();
        const std::string prefix = "urn:plynth:schema:";
        if (id.rfind(prefix, 0) != 0) throw std::invalid_argument("unknown schema " + id);
        const std::string rest = id.substr(prefix.size());
        const std::string name = rest.substr(0, rest.rfind(':'));
        const std::string loaded = readTextFile(std::filesystem::path(PLYNTH_SCHEMA_DIR) / (name + ".schema.json"));
        if (loaded.empty()) throw std::invalid_argument("could not read the schema " + name);
        schema = nlohmann::json::parse(loaded);
    };
    nlohmann::json_schema::json_validator validator(loader);
    try {
        validator.set_root_schema(nlohmann::json::parse(text));
        validator.validate(instance);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

// Same as schemaProblem for text, which must hold JSON.
inline std::string schemaProblemForText(const std::string& schemaFile, const std::string& jsonText)
{
    const auto parsed = nlohmann::json::parse(jsonText, nullptr, false);
    if (parsed.is_discarded()) return "not JSON";
    return schemaProblem(schemaFile, parsed);
}

}
