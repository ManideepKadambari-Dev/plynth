#pragma once

#include "../Status.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// A real light an asset carries, such as the bulb of a lamp or a pendant (info.json "lights", written only when set).
// Placed items of the asset get it at their own place: it follows the item and its tilt, and shows in the 3D view,
// renders, exports and the Unreal link. Positions and directions are in the asset's own frame, the one asset.blend
// has: x to the right, y back (the asset's front faces -y), z up, metres from its pivot (bottom centre). An asset may
// carry several, such as one for each bulb of a three bulb pendant, or white headlights and red tail lights.
struct AssetLight {
    std::string type = "point";                // "point", "spot" or "rect"
    std::array<double, 3> colour{1.0, 0.9, 0.8}; // red, green and blue from 0 to 1
    double power = 10.0;                       // LED watts, about 100 lumens each, like light strips and fixtures
    double angle = 60.0;                       // spot: the full cone in degrees, above 0 up to 180
    double width = 0.2;                        // rect: size in metres
    double height = 0.2;
    std::array<double, 3> offset{0.0, 0.0, 0.5}; // where the bulb is
    std::array<double, 3> facing{0.0, 0.0, -1.0}; // the way a spot or rect shines, and the way a tube runs
    // Issue 294: the size of a point or spot light's bulb in metres, so shadows are soft and highlights the right size.
    // radius is the bulb's radius, length the length of a tube along facing. 0: a light from a point.
    double radius = 0.0;
    double length = 0.0;
    // Material names of the asset (AssetInfo::materials) that glow with this light: the bulb, tube or diffuser. Sorted,
    // each once. Empty: nothing of the asset glows with it.
    std::vector<std::string> bulbSlots;
    // 0.6.1 (issue 299), each written only when set. The IES profile that shapes the light (IesProfiles.h), and whether
    // its brightness comes from the profile instead of power.
    std::optional<std::string> ies;
    bool iesBrightness = false;

    bool operator==(const AssetLight&) const = default;
};

// Issue 291: the glow of one material of an asset (info.json "glows"), when it is not simply that of its lights.
struct AssetGlow {
    std::string slot;                            // a material name of the asset
    std::optional<std::array<double, 3>> colour; // red, green and blue from 0 to 1; empty: the colour of its lights
    std::optional<double> strength;              // candela per square metre (nits); empty: from its lights

    bool operator==(const AssetGlow&) const = default;
};

// One separate piece of a material, measured in Blender at import and refresh (info.json "pieces"): touching or
// overlapping islands of its faces count as one piece, so a bulb's glass and its inner shell are one.
struct AssetPiece {
    std::array<double, 3> centre{0.0, 0.0, 0.0}; // the middle of its box, in the asset's frame
    std::array<double, 3> size{0.0, 0.0, 0.0};   // the box along x, y and z in metres
    double area = 0.0;                           // the area of its faces in square metres

    bool operator==(const AssetPiece&) const = default;
};

// The pieces of one material of an asset. A material of more than kMaxMaterialPieces pieces has one piece for all.
struct AssetMaterialPieces {
    std::string material;
    std::vector<AssetPiece> pieces;

    bool operator==(const AssetMaterialPieces&) const = default;
};

inline constexpr std::size_t kMaxMaterialPieces = 16;

// The lower case type names an AssetLight may have.
inline constexpr std::array<std::string_view, 3> kAssetLightTypes{"point", "spot", "rect"};

// The largest bulb radius and tube length an asset light may have, in metres.
inline constexpr double kMaxBulbRadius = 10.0;
inline constexpr double kMaxBulbLength = 100.0;
// The largest glow strength in nits: far brighter than any lamp's surface.
inline constexpr double kMaxGlowNits = 10000000.0;
// The glowing area taken for a bulb that was not measured: a bulb of about 3 cm radius.
inline constexpr double kDefaultBulbArea = 0.01;

// Checks a light: a known type, finite numbers, colour from 0 to 1, power from 0 to 100000 watts, a spot angle above 0
// up to 180, a rect size above 0, a bulb radius from 0 to kMaxBulbRadius and a length from 0 to kMaxBulbLength, a facing
// that is not zero, and bulb slots that are listed once. InvalidValue with a plain sentence.
Status checkAssetLight(const AssetLight& light);

// Checks the glows of an asset: a slot name that is not empty and listed once, a colour from 0 to 1 and a strength from 0
// to kMaxGlowNits. InvalidValue with a plain sentence.
Status checkAssetGlows(const std::vector<AssetGlow>& glows);

// Checks measured pieces: a material named once, at most kMaxMaterialPieces pieces each, finite numbers, sizes and areas
// not below 0. InvalidValue with a plain sentence.
Status checkAssetPieces(const std::vector<AssetMaterialPieces>& pieces);

// The pieces of the given materials, those that touch or overlap joined into one, so a bulb whose glass and filament are
// two materials is one piece. Empty when none of them was measured.
std::vector<AssetPiece> bulbPieces(const std::vector<AssetMaterialPieces>& pieces, const std::vector<std::string>& slots);

// The light shaped and placed at a measured bulb piece (issue 294): its offset is the piece's middle. With chooseType
// the type comes from the piece: a flat panel gives a rect light of its size facing out of its flat side, a long thin
// part a point light with the tube's length along it and its radius, and anything rounder a point light with its
// radius. Without chooseType the type stays and only the size and place follow the piece.
AssetLight lightAtPiece(AssetLight light, const AssetPiece& piece, bool chooseType);

// Issue 291 and 294: the lights of an asset with one light at each separate piece of the glowing materials of light,
// the light's power shared out evenly. light itself, unchanged, when its bulb slots have no measured piece.
std::vector<AssetLight> lightsAtBulbs(const AssetLight& light, const std::vector<AssetMaterialPieces>& pieces, bool chooseType);

// How one material of an asset glows: its colour and its brightness in nits.
struct AssetGlowLook {
    std::string slot;
    std::array<double, 3> colour{1.0, 1.0, 1.0};
    double nits = 0.0;

    bool operator==(const AssetGlowLook&) const = default;
};

// The materials of an asset that glow, sorted by name: each bulb slot of its lights and each glow with a strength. The
// colour is the glow's own or that of the first light that lists the slot. The brightness is the glow's own, or the
// lumens of the lights that list the slot (a light's lumens shared out by the area of its slots) over pi times the
// slot's measured area (kDefaultBulbArea for each light when it was not measured): the brightness of a surface that
// gives out that light evenly.
std::vector<AssetGlowLook> assetGlowLooks(const std::vector<AssetLight>& lights, const std::vector<AssetGlow>& glows,
                                          const std::optional<std::vector<AssetMaterialPieces>>& pieces);

// The Blender emission strength of a glow of so many nits. A bulb of kDefaultBulbArea at a light of so many LED watts
// gets watts / 2, as it did before glows were measured.
double glowBlenderStrength(double nits);

}
