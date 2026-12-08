#include "../../core/src/catalog/MapExtras.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <string>
#include <utility>

using namespace plynth;

namespace {

namespace fs = std::filesystem;

// Reads a file of the Blender scripts as text.
std::string readScript(const std::string& relative)
{
    std::ifstream in(fs::path(PLYNTH_SOURCE_DIR) / "blender" / "plynth" / fs::path(relative), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Reads the number a script gives a name, as in NAME = 0.02.
double scriptNumber(const std::string& text, const std::string& name)
{
    std::smatch found;
    const std::regex pattern("\n" + name + R"( = (-?[0-9.]+))");
    REQUIRE(std::regex_search(text, found, pattern));
    return std::stod(found[1].str());
}

// Reads the worker's SURFACE_RANGES table of sidecar.py: {key: (low, high)}.
std::map<std::string, std::pair<double, double>> workerRanges()
{
    const std::string text = readScript("materials/sidecar.py");
    const auto start = text.find("SURFACE_RANGES = {");
    REQUIRE(start != std::string::npos);
    const std::string table = text.substr(start, text.find('}', start) - start);
    std::map<std::string, std::pair<double, double>> ranges;
    const std::regex entry(R"re("(\w+)": \((-?[0-9.]+), (-?[0-9.]+)\))re");
    for (auto it = std::sregex_iterator(table.begin(), table.end(), entry); it != std::sregex_iterator(); ++it) {
        ranges[(*it)[1].str()] = {std::stod((*it)[2].str()), std::stod((*it)[3].str())};
    }
    return ranges;
}

// Says whether core reads a surface with one number.
bool accepts(const std::string& key, double value)
{
    MaterialMaps maps;
    return !mapextras::surfaceFromJson(mapextras::Json{{key, value}}, "/surface", maps).has_value();
}

}

TEST_CASE("the worker's material.json ranges are the ones core reads", "[core][mapextras]")
{
    const auto ranges = workerRanges();
    REQUIRE(ranges.size() == 6);
    for (const auto& [key, range] : ranges) {
        INFO(key);
        CHECK(accepts(key, range.first));
        CHECK(accepts(key, range.second));
        CHECK_FALSE(accepts(key, range.first - 0.001));
        CHECK_FALSE(accepts(key, range.second + 0.001));
    }
}

TEST_CASE("the surface numbers the worker writes by default stay inside core's ranges", "[core][mapextras]")
{
    const std::string extras = readScript("materials/extras.py");
    const std::string fab = readScript("stores/fab_materials.py");
    const std::string maths = readScript("materials/map_math.py");
    CHECK(accepts("emission_strength", scriptNumber(extras, "MAX_STRENGTH")));
    CHECK(accepts("height_scale", scriptNumber(extras, "MAX_SCALE")));
    CHECK(accepts("height_scale", scriptNumber(fab, "DEFAULT_HEIGHT_SCALE")));
    CHECK(accepts("ior", scriptNumber(fab, "DEFAULT_GLASS_IOR")));
    CHECK(accepts("ior", scriptNumber(fab, "DEFAULT_IOR")));
    CHECK(accepts("height_scale", scriptNumber(maths, "MAX_HEIGHT_SCALE")));
    CHECK(accepts("emission_strength", scriptNumber(maths, "MAX_EMISSION_STRENGTH")));
}

TEST_CASE("an IOR is written with a specular map and no transmission", "[core][mapextras]")
{
    MaterialMaps maps;
    maps.specular.origin = MapOrigin::File;
    maps.surface.ior = 1.45;
    const mapextras::Json json = mapextras::surfaceToJson(maps);
    REQUIRE(json.is_object());
    CHECK(json["ior"].get<double>() == 1.45);
}
