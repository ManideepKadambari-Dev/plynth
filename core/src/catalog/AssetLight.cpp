#include "plynth/core/catalog/AssetLight.h"

#include "plynth/core/IesProfiles.h"
#include "plynth/core/LightOutput.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace plynth {

namespace {

// A piece whose thinnest side is below this share of its middle side is a flat panel.
constexpr double kFlatShare = 0.25;
// A piece whose longest side is at least this many times its middle side is a tube.
constexpr double kTubeTimes = 3.0;
// Pieces closer than this, in metres, count as touching.
constexpr double kTouching = 0.005;
// The smallest side a rect light made from a piece gets, in metres.
constexpr double kMinRectSide = 0.01;
// The Blender emission strength of each watt of a light at a bulb of kDefaultBulbArea (the light strip glow, 2 W).
constexpr double kWattsPerGlowStrength = 2.0;

// True when every number is finite.
bool finite(const std::array<double, 3>& values)
{
    return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); });
}

// True when two boxes, each a middle and a size, touch or overlap.
bool touching(const AssetPiece& a, const AssetPiece& b)
{
    for (std::size_t i = 0; i < 3; ++i) {
        const double gap = std::abs(a.centre[i] - b.centre[i]) - (a.size[i] + b.size[i]) / 2.0;
        if (gap > kTouching) return false;
    }
    return true;
}

// One piece that holds both boxes, with both areas.
AssetPiece joined(const AssetPiece& a, const AssetPiece& b)
{
    AssetPiece out;
    for (std::size_t i = 0; i < 3; ++i) {
        const double low = std::min(a.centre[i] - a.size[i] / 2.0, b.centre[i] - b.size[i] / 2.0);
        const double high = std::max(a.centre[i] + a.size[i] / 2.0, b.centre[i] + b.size[i] / 2.0);
        out.centre[i] = (low + high) / 2.0;
        out.size[i] = high - low;
    }
    out.area = a.area + b.area;
    return out;
}

// A unit direction along one axis, pointing the given way.
std::array<double, 3> along(std::size_t axis, double sign)
{
    std::array<double, 3> out{0.0, 0.0, 0.0};
    out[axis] = sign < 0.0 ? -1.0 : 1.0;
    return out;
}

// The way a flat panel shines out of its flat side: down for a level panel, else away from the asset's middle, to the
// front when it stands in the middle.
std::array<double, 3> outOf(std::size_t axis, const AssetPiece& piece)
{
    if (axis == 2) return along(2, -1.0);
    if (axis == 1) return along(1, piece.centre[1] > 1e-6 ? 1.0 : -1.0);
    return along(0, piece.centre[0] < -1e-6 ? -1.0 : 1.0);
}

// The measured area of a material, or empty when it was not measured.
std::optional<double> measuredArea(const std::optional<std::vector<AssetMaterialPieces>>& pieces, const std::string& slot)
{
    if (!pieces) return std::nullopt;
    for (const AssetMaterialPieces& m : *pieces) {
        if (m.material != slot) continue;
        double area = 0.0;
        for (const AssetPiece& p : m.pieces) area += p.area;
        if (area > 0.0) return area;
        return std::nullopt;
    }
    return std::nullopt;
}

}

// Checks the light of an asset.
Status checkAssetLight(const AssetLight& light)
{
    if (std::find(kAssetLightTypes.begin(), kAssetLightTypes.end(), light.type) == kAssetLightTypes.end()) {
        return fail(ErrorCode::InvalidValue, "The light type \"" + light.type + "\" is not point, spot or rect.");
    }
    for (const double c : light.colour) {
        if (!std::isfinite(c) || c < 0.0 || c > 1.0) {
            return fail(ErrorCode::InvalidValue, "The light colour must be red, green and blue from 0 to 1.");
        }
    }
    if (!std::isfinite(light.power) || light.power < 0.0 || light.power > 100000.0) {
        return fail(ErrorCode::InvalidValue, "The light power must be from 0 to 100000 watts.");
    }
    if (!std::isfinite(light.angle) || !(light.angle > 0.0) || light.angle > 180.0) {
        return fail(ErrorCode::InvalidValue, "The spot angle must be above 0 and at most 180 degrees.");
    }
    if (!std::isfinite(light.width) || !(light.width > 0.0) || !std::isfinite(light.height) || !(light.height > 0.0)) {
        return fail(ErrorCode::InvalidValue, "The size of a rect light must be above 0.");
    }
    if (!std::isfinite(light.radius) || light.radius < 0.0 || light.radius > kMaxBulbRadius) {
        return fail(ErrorCode::InvalidValue, "The bulb radius must be from 0 to 10 metres.");
    }
    if (!std::isfinite(light.length) || light.length < 0.0 || light.length > kMaxBulbLength) {
        return fail(ErrorCode::InvalidValue, "The tube length must be from 0 to 100 metres.");
    }
    if (!finite(light.offset)) return fail(ErrorCode::InvalidValue, "The light offset must be finite numbers.");
    double length = 0.0;
    for (const double v : light.facing) {
        if (!std::isfinite(v)) return fail(ErrorCode::InvalidValue, "The light direction must be finite numbers.");
        length += v * v;
    }
    if (!(length > 1e-12)) return fail(ErrorCode::InvalidValue, "The light direction cannot be zero.");
    std::set<std::string> seen;
    for (const std::string& slot : light.bulbSlots) {
        if (slot.empty()) return fail(ErrorCode::InvalidValue, "A bulb slot name cannot be empty.");
        if (!seen.insert(slot).second) return fail(ErrorCode::InvalidValue, "The bulb slot \"" + slot + "\" is listed twice.");
    }
    if (light.ies && !isIesName(*light.ies)) {
        return fail(ErrorCode::InvalidValue, "The IES profile \"" + *light.ies + "\" is not a lower case name.");
    }
    return {};
}

// Checks the glows of an asset.
Status checkAssetGlows(const std::vector<AssetGlow>& glows)
{
    std::set<std::string> seen;
    for (const AssetGlow& glow : glows) {
        if (glow.slot.empty()) return fail(ErrorCode::InvalidValue, "A glow slot name cannot be empty.");
        if (!seen.insert(glow.slot).second) return fail(ErrorCode::InvalidValue, "The glow slot \"" + glow.slot + "\" is listed twice.");
        if (glow.colour) {
            for (const double c : *glow.colour) {
                if (!std::isfinite(c) || c < 0.0 || c > 1.0) {
                    return fail(ErrorCode::InvalidValue, "The glow colour must be red, green and blue from 0 to 1.");
                }
            }
        }
        if (glow.strength && (!std::isfinite(*glow.strength) || *glow.strength < 0.0 || *glow.strength > kMaxGlowNits)) {
            return fail(ErrorCode::InvalidValue, "The glow strength must be from 0 to 10000000 nits.");
        }
    }
    return {};
}

// Checks measured pieces.
Status checkAssetPieces(const std::vector<AssetMaterialPieces>& pieces)
{
    std::set<std::string> seen;
    for (const AssetMaterialPieces& m : pieces) {
        if (m.material.empty()) return fail(ErrorCode::InvalidValue, "A measured material has no name.");
        if (!seen.insert(m.material).second) return fail(ErrorCode::InvalidValue, "The material \"" + m.material + "\" is measured twice.");
        if (m.pieces.size() > kMaxMaterialPieces) {
            return fail(ErrorCode::InvalidValue, "The material \"" + m.material + "\" has more than 16 pieces.");
        }
        for (const AssetPiece& p : m.pieces) {
            if (!finite(p.centre) || !finite(p.size) || !std::isfinite(p.area) || p.area < 0.0 ||
                std::any_of(p.size.begin(), p.size.end(), [](double v) { return v < 0.0; })) {
                return fail(ErrorCode::InvalidValue, "A piece of the material \"" + m.material + "\" has a bad size.");
            }
        }
    }
    return {};
}

// The pieces of some materials, touching ones joined.
std::vector<AssetPiece> bulbPieces(const std::vector<AssetMaterialPieces>& pieces, const std::vector<std::string>& slots)
{
    std::vector<AssetPiece> found;
    for (const AssetMaterialPieces& m : pieces) {
        if (std::find(slots.begin(), slots.end(), m.material) == slots.end()) continue;
        found.insert(found.end(), m.pieces.begin(), m.pieces.end());
    }
    bool merged = true;
    while (merged) {
        merged = false;
        for (std::size_t i = 0; i < found.size() && !merged; ++i) {
            for (std::size_t j = i + 1; j < found.size(); ++j) {
                if (!touching(found[i], found[j])) continue;
                found[i] = joined(found[i], found[j]);
                found.erase(found.begin() + static_cast<std::ptrdiff_t>(j));
                merged = true;
                break;
            }
        }
    }
    std::sort(found.begin(), found.end(), [](const AssetPiece& a, const AssetPiece& b) { return a.centre < b.centre; });
    return found;
}

// A light shaped and placed at a bulb piece.
AssetLight lightAtPiece(AssetLight light, const AssetPiece& piece, bool chooseType)
{
    light.offset = piece.centre;
    std::array<std::size_t, 3> axes{0, 1, 2};
    std::sort(axes.begin(), axes.end(), [&](std::size_t a, std::size_t b) { return piece.size[a] > piece.size[b]; });
    const double longest = piece.size[axes[0]];
    const double middle = piece.size[axes[1]];
    const double thinnest = piece.size[axes[2]];
    light.radius = 0.0;
    light.length = 0.0;
    if (!(longest > 0.0)) return light;
    const bool flat = thinnest < kFlatShare * middle;
    const bool tube = !flat && longest >= kTubeTimes * middle;
    if (chooseType) light.type = flat ? "rect" : "point";
    if (light.type == "rect") {
        light.width = std::max(longest, kMinRectSide);
        light.height = std::max(middle, kMinRectSide);
        if (flat) light.facing = outOf(axes[2], piece);
    } else if (tube && light.type == "point") {
        light.radius = std::min((middle + thinnest) / 4.0, kMaxBulbRadius);
        light.length = std::min(longest, kMaxBulbLength);
        light.facing = along(axes[0], 1.0);
    } else if (flat) {
        light.radius = std::min((longest + middle) / 4.0, kMaxBulbRadius);
    } else {
        light.radius = std::min((longest + middle + thinnest) / 6.0, kMaxBulbRadius);
    }
    return light;
}

// One light at each separate piece of the light's glowing materials.
std::vector<AssetLight> lightsAtBulbs(const AssetLight& light, const std::vector<AssetMaterialPieces>& pieces, bool chooseType)
{
    const std::vector<AssetPiece> found = bulbPieces(pieces, light.bulbSlots);
    if (found.empty()) return {light};
    std::vector<AssetLight> out;
    for (const AssetPiece& piece : found) {
        AssetLight one = lightAtPiece(light, piece, chooseType);
        one.power = light.power / static_cast<double>(found.size());
        out.push_back(std::move(one));
    }
    return out;
}

// The materials of an asset that glow, with their colour and brightness.
std::vector<AssetGlowLook> assetGlowLooks(const std::vector<AssetLight>& lights, const std::vector<AssetGlow>& glows,
                                          const std::optional<std::vector<AssetMaterialPieces>>& pieces)
{
    std::map<std::string, AssetGlowLook> looks;
    std::map<std::string, double> lumens;  // over a measured area
    std::map<std::string, double> guessed; // nits of the lights at a slot not measured
    std::set<std::string> coloured;
    for (const AssetLight& light : lights) {
        if (light.bulbSlots.empty()) continue;
        std::vector<std::optional<double>> areas;
        double total = 0.0;
        bool allMeasured = true;
        for (const std::string& slot : light.bulbSlots) {
            areas.push_back(measuredArea(pieces, slot));
            if (areas.back()) total += *areas.back();
            else allMeasured = false;
        }
        const double given = assetLightLumens(light.power);
        for (std::size_t i = 0; i < light.bulbSlots.size(); ++i) {
            const std::string& slot = light.bulbSlots[i];
            AssetGlowLook& look = looks[slot];
            look.slot = slot;
            if (coloured.insert(slot).second) look.colour = light.colour;
            const double share = allMeasured && total > 0.0 ? given * *areas[i] / total
                                                            : given / static_cast<double>(light.bulbSlots.size());
            if (areas[i]) lumens[slot] += share;
            else guessed[slot] += share / (std::numbers::pi * kDefaultBulbArea);
        }
    }
    for (auto& [slot, look] : looks) {
        look.nits = guessed[slot];
        if (const std::optional<double> area = measuredArea(pieces, slot)) look.nits += lumens[slot] / (std::numbers::pi * *area);
    }
    for (const AssetGlow& glow : glows) {
        if (!looks.count(glow.slot) && !glow.strength) continue;
        AssetGlowLook& look = looks[glow.slot];
        look.slot = glow.slot;
        if (glow.colour) look.colour = *glow.colour;
        if (glow.strength) look.nits = *glow.strength;
    }
    std::vector<AssetGlowLook> out;
    for (auto& [slot, look] : looks) {
        look.nits = std::min(look.nits, kMaxGlowNits);
        if (look.nits > 0.0) out.push_back(look);
    }
    return out;
}

// The Blender emission strength of a glow.
double glowBlenderStrength(double nits)
{
    return nits * std::numbers::pi * kDefaultBulbArea / (kLumensPerWatt * kWattsPerGlowStrength);
}

}
