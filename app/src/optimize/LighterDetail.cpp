#include "LighterDetail.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace plynth::app {

namespace {

constexpr double kFinestMm = 0.05;
constexpr double kCoarsestMm = 2.0;

double round2(double value)
{
    return std::round(value * 100.0) / 100.0;
}

}

// Each step multiplies the distance by the same amount, on both sides of the default. The shading and texture limits
// follow more slowly, since a large turn or slide is seen sooner than a small move of the surface.
plynth::LighterSettings settingsForDetail(int detail)
{
    const plynth::LighterSettings usual;
    detail = std::clamp(detail, 0, kDetailMost);
    if (detail == kDetailDefault)
        return usual;
    const double distance =
        detail > kDetailDefault
            ? usual.distanceMm * std::pow(kFinestMm / usual.distanceMm,
                                          double(detail - kDetailDefault) / (kDetailMost - kDetailDefault))
            : kCoarsestMm * std::pow(usual.distanceMm / kCoarsestMm, double(detail) / kDetailDefault);
    const double ratio = distance / usual.distanceMm;
    plynth::LighterSettings out;
    out.distanceMm = std::clamp(round2(distance), kFinestMm, kCoarsestMm);
    out.normalDegrees = round2(usual.normalDegrees * std::sqrt(ratio));
    out.uvShiftMm = round2(usual.uvShiftMm * std::pow(ratio, 0.75));
    return out;
}

// Looks for the position whose distance is nearest, by ratio.
int detailForSettings(const plynth::LighterSettings& settings)
{
    if (settings.distanceMm == plynth::LighterSettings{}.distanceMm)
        return kDetailDefault;
    const double wanted = std::log(std::clamp(settings.distanceMm, kFinestMm, kCoarsestMm));
    int best = kDetailDefault;
    double nearest = 1e9;
    for (int detail = 0; detail <= kDetailMost; ++detail) {
        const double off = std::abs(std::log(settingsForDetail(detail).distanceMm) - wanted);
        if (off < nearest) {
            nearest = off;
            best = detail;
        }
    }
    return best;
}

// Writes millions with one decimal and thousands with none.
std::string shortCount(long long count)
{
    char text[32];
    if (count >= 999500)
        std::snprintf(text, sizeof(text), "%.1f M", double(count) / 1e6);
    else if (count >= 1000)
        std::snprintf(text, sizeof(text), "%.0f k", double(count) / 1e3);
    else
        std::snprintf(text, sizeof(text), "%lld", count);
    return text;
}

// Only a copy that fits the original of today can be used, and only one in use can be left again.
LighterActions lighterActions(plynth::LighterState state)
{
    return {state == plynth::LighterState::Made, state == plynth::LighterState::Accepted};
}

}
