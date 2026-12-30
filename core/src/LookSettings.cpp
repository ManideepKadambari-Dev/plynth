#include "plynth/core/LookSettings.h"

#include <cmath>
#include <cstdio>

namespace plynth {

namespace {

// Joins a path and a field name into a where pointer, or gives empty when there is no path.
std::string at(const std::string& path, const char* field)
{
    if (path.empty()) return {};
    return path + "/" + field;
}

// Fails unless a number is finite and from low to high, allowing for rounding.
Status checkRange(double value, double low, double high, const std::string& what, const std::string& where)
{
    if (std::isfinite(value) && value >= low - 1e-9 && value <= high + 1e-9) return {};
    char range[64];
    std::snprintf(range, sizeof range, "from %g to %g", low, high);
    return fail(ErrorCode::InvalidValue, "The " + what + " must be " + range + ".", where);
}

}

// Checks the weathering amount, dirt height and seed and the bevel width.
Status checkLookSettings(const LookSettings& look, const std::string& path)
{
    if (look.weathering) {
        const Weathering& w = *look.weathering;
        const std::string base = path.empty() ? std::string() : path + "/weathering";
        if (Status s = checkRange(w.amount, kMinWeatheringAmount, kMaxWeatheringAmount, "weathering amount", at(base, "amount"));
            !s.ok()) {
            return s;
        }
        if (Status s = checkRange(w.dirtHeight, 0.0, kMaxDirtHeight, "dirt height", at(base, "dirt_height")); !s.ok()) return s;
        if (w.seed < 0) {
            return fail(ErrorCode::InvalidValue, "The weathering seed must be a whole number from 0 to 2147483647.", at(base, "seed"));
        }
    }
    if (look.bevel) {
        if (Status s = checkRange(*look.bevel, kMinLookBevel, kMaxLookBevel, "bevel width", at(path, "bevel")); !s.ok()) return s;
    }
    return {};
}

// The project's bevel width, or the build's.
double lookBevelWidth(const LookSettings& look, double buildWidth)
{
    return look.bevel.value_or(buildWidth);
}

// True when weathering, a bevel width or weighted normals are set.
bool lookChangesBuild(const LookSettings& look)
{
    return look.weathering.has_value() || look.bevel.has_value() || look.weightedNormals;
}

}
