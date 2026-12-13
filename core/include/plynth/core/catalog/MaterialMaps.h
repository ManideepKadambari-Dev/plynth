#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace plynth {

// The image maps of a surface material, shared by catalog materials (MaterialInfo.h) and the materials inside
// assets (AssetInfo.h). The conventions are the ones at the top of MaterialInfo.h: every channel the 3D preview
// and Unreal read is an image, base color sRGB, the rest linear and grey maps read from the red channel,
// normals in the OpenGL convention.

// The first six are the channels every material lists. The rest are the extra channels of issue 167: a material
// lists one only when its source sets it to something other than the Principled default, by an image or a value.
// Colour maps (emission, specular_tint, sheen_tint) are sRGB like base color, grey maps are linear and read from
// red, normal maps are OpenGL, all at full source size.
enum class MapChannel {
    BaseColor, Normal, Roughness, Metallic, Opacity, Occlusion,
    Emission,          // "emission": glow colour, sRGB
    Height,            // "height": grey, linear, the midlevel is the surface
    Specular,          // "specular": grey, Specular IOR Level (0.5 is the plain dielectric value)
    SpecularTint,      // "specular_tint": colour, sRGB
    Transmission,      // "transmission": grey, Transmission Weight (glass)
    Subsurface,        // "subsurface": grey, Subsurface Weight
    SubsurfaceRadius,  // "subsurface_radius": colour, linear, scaled to 0..1 by MaterialSurface::subsurfaceScale
    Sheen,             // "sheen": grey
    SheenTint,         // "sheen_tint": colour, sRGB
    SheenRoughness,    // "sheen_roughness": grey
    Coat,              // "coat": grey, clear coat weight
    CoatRoughness,     // "coat_roughness": grey
    CoatNormal,        // "coat_normal": normal map, OpenGL
};

// The six channels every material lists, in the order above, so loops over it write what 0.4.3 wrote.
std::span<const MapChannel> allMapChannels();

// The extra channels, Emission to CoatNormal.
std::span<const MapChannel> extraMapChannels();

// "base_color", "normal", "roughness", "metallic", "opacity", "occlusion", the extra names above, and back. Empty
// for an unknown name.
std::string_view mapChannelName(MapChannel channel);
std::optional<MapChannel> mapChannelFromName(std::string_view name);

// True for the six channels every material lists.
bool isBaseMapChannel(MapChannel channel);

// How a map was made.
enum class MapOrigin {
    File,  // "file": from an image of the source; detail is its file name
    Value, // "value": a constant image from a single value; detail is the value, for example "0.85"
    Baked, // "baked": rendered from a Blender material's nodes with Eevee
    None,  // "none": there is no map (opacity of an opaque material, a missing occlusion)
};

std::string_view mapOriginName(MapOrigin origin);
std::optional<MapOrigin> mapOriginFromName(std::string_view name);

struct MaterialMap {
    std::string file; // relative to the item folder with forward slashes, "textures/normal.png";
                      // empty when origin is None
    MapOrigin origin = MapOrigin::None;
    std::string detail;

    bool operator==(const MaterialMap&) const = default;
};

// The numbers that go with the extra maps. Each is written to files only when its map is there.
struct MaterialSurface {
    double emissionStrength = 0.0;     // "emission_strength": Blender's Emission Strength, 0 to 1000
    double heightScale = 0.0;          // "height_scale": metres between black and white of the height map
    double heightMidlevel = 0.5;       // "height_midlevel"
    std::string displacement = "bump"; // "displacement": "bump", "displacement" or "both", as the source used it
    double ior = 1.5;                  // "ior": with a transmission map, or a specular map from IOR
    double subsurfaceScale = 0.0;      // "subsurface_scale": metres, the radius map's 1.0
    double coatIor = 1.5;              // "coat_ior"

    bool operator==(const MaterialSurface&) const = default;
};

// What a model file says about a material of an asset beyond its maps (glTF says it; other formats leave it empty).
struct SourceSurface {
    bool twoSided = false;             // "two_sided", written only when true: it shows both of its sides
    std::string alphaMode;             // "mask" (cut at alphaCutoff) or "blend" (faded); empty when the file does
                                       // not say, and the opacity map is then a cut-out as before
    std::optional<double> alphaCutoff; // "alpha_cutoff", with "mask": the level the opacity map is cut at, 0 to 1

    bool operator==(const SourceSurface&) const = default;
};

struct MaterialMaps {
    MaterialMap baseColor;
    MaterialMap normal;
    MaterialMap roughness;
    MaterialMap metallic;
    MaterialMap opacity;
    MaterialMap occlusion;
    MaterialMap emission, height, specular, specularTint, transmission, subsurface, subsurfaceRadius, sheen,
        sheenTint, sheenRoughness, coat, coatRoughness, coatNormal;
    MaterialSurface surface;

    bool operator==(const MaterialMaps&) const = default;
};

// True when the material has any extra map (origin not None).
bool hasExtraMaps(const MaterialMaps& maps);

const MaterialMap& materialMap(const MaterialMaps& maps, MapChannel channel);
MaterialMap& materialMap(MaterialMaps& maps, MapChannel channel);

}
