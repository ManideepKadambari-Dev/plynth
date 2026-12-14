#include "plynth/core/LightOutput.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

constexpr double kPi = 3.14159265358979323846;

}

double markerLumens(LightKind kind, double roomArea)
{
    switch (kind) {
    case LightKind::Wall: return kWallLumens;
    case LightKind::Standing: return kStandingLumens;
    case LightKind::Ceiling: break;
    }
    return std::clamp(kCeilingLumensPerSquareMetre * std::max(roomArea, 0.0), kMinCeilingLumens, kMaxCeilingLumens);
}

double stripMaxLumensPerMetre(LightStripKind kind)
{
    switch (kind) {
    case LightStripKind::Cove: return kCoveLumensPerMetre;
    case LightStripKind::Soffit: return kSoffitLumensPerMetre;
    case LightStripKind::Edge: return kEdgeLumensPerMetre;
    case LightStripKind::Step: return kStepLumensPerMetre;
    }
    return kCoveLumensPerMetre;
}

double stripMaxWattsPerMetre(LightStripKind kind)
{
    return stripMaxLumensPerMetre(kind) / kLumensPerWatt;
}

double stripLumensPerMetre(LightStripKind kind, double wattsPerMetre)
{
    return std::clamp(wattsPerMetre * kLumensPerWatt, 0.0, stripMaxLumensPerMetre(kind));
}

double fixtureLumens(double watts, double roomArea, std::size_t count)
{
    double most = kMaxFixtureLumens;
    if (roomArea > 0.0 && count > 0) {
        most = std::clamp(kFixtureLumensPerSquareMetre * roomArea / static_cast<double>(count), kMinFixtureLumens, kMaxFixtureLumens);
    }
    return std::clamp(watts * kLumensPerWatt, 0.0, most);
}

double assetLightLumens(double ledWatts)
{
    return ledWatts * kLumensPerWatt;
}

double blenderWatts(double lumens)
{
    return lumens * kBlenderWattsAt / kBlenderLumensAt;
}

double lumensOfBlenderWatts(double watts)
{
    return watts * kBlenderLumensAt / kBlenderWattsAt;
}

double lightReach(double lumens)
{
    const double candela = std::max(lumens, 0.0) / kPi;
    return std::clamp(std::sqrt(candela / kReachLux), kMinLightReach, kMaxLightReach);
}

double lightRange(double lumens, std::optional<double> roomReach)
{
    const double reach = lightReach(lumens);
    if (!roomReach || *roomReach <= 0.0) return reach;
    return std::max(kMinLightReach, std::min(reach, *roomReach));
}

double glowNits(double lumens, double area)
{
    if (!(area > 0.0)) return 0.0;
    return std::max(lumens, 0.0) / (kPi * area);
}

bool stripCastsShadows(LightStripKind kind)
{
    return kind != LightStripKind::Step;
}

}
