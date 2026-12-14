#pragma once

#include "../Status.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// A real light an asset carries, such as the bulb of a lamp or a pendant (info.json "light", written only when set).
// Placed items of the asset get it at their own place: it follows the item and its tilt, and shows in the 3D view,
// renders, exports and the Unreal link. Positions and directions are in the asset's own frame, the one asset.blend
// has: x to the right, y back (the asset's front faces -y), z up, metres from its pivot (bottom centre).
struct AssetLight {
    std::string type = "point";                // "point", "spot" or "rect"
    std::array<double, 3> colour{1.0, 0.9, 0.8}; // red, green and blue from 0 to 1
    double power = 10.0;                       // LED watts, about 100 lumens each, like light strips and fixtures
    double angle = 60.0;                       // spot: the full cone in degrees, above 0 up to 180
    double width = 0.2;                        // rect: size in metres
    double height = 0.2;
    std::array<double, 3> offset{0.0, 0.0, 0.5}; // where the bulb is
    std::array<double, 3> facing{0.0, 0.0, -1.0}; // the way a spot or rect shines
    // Material names of the asset (AssetInfo::materials) that glow with the light: the bulb, tube or diffuser. Sorted,
    // each once. Empty: nothing of the asset glows.
    std::vector<std::string> bulbSlots;
    // 0.6.1 (issue 299), each written only when set. The IES profile that shapes the light (IesProfiles.h), and whether
    // its brightness comes from the profile instead of power.
    std::optional<std::string> ies;
    bool iesBrightness = false;

    bool operator==(const AssetLight&) const = default;
};

// The lower case type names an AssetLight may have.
inline constexpr std::array<std::string_view, 3> kAssetLightTypes{"point", "spot", "rect"};

// Checks a light: a known type, finite numbers, colour from 0 to 1, power from 0 to 100000 watts, a spot angle above 0
// up to 180, a rect size above 0, a facing that is not zero, and bulb slots that are listed once. InvalidValue with a
// plain sentence.
Status checkAssetLight(const AssetLight& light);

}
