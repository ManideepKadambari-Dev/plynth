#pragma once

#include "ExportMaterials.h"

#include <nlohmann/json.hpp>

#include <string_view>
#include <vector>

namespace plynth {

// Issue 167. What a material needs from any engine, in engine neutral words. Filled by exportMaterialSet from the
// maps (catalog/MaterialMaps.h) and the blend rule; an engine link maps it onto its own master material. Written as
// the "description" of an export materials file entry, only when the material has an extra channel.

enum class SurfaceModel { Standard, Subsurface, ClearCoat, Sheen }; // "standard", "subsurface", "clear_coat", "sheen"

enum class MaterialFeature { Emission, Transmission, Subsurface, Sheen, ClearCoat, Height, Specular };
// names: "emission", "transmission", "subsurface", "sheen", "clear_coat", "height", "specular"

struct MaterialOverrides {
    MaterialBlend blend = MaterialBlend::Opaque; // opaque, masked, translucent
    SurfaceModel model = SurfaceModel::Standard; // one per material; see describeMaterial
    bool twoSided = false;

    bool operator==(const MaterialOverrides&) const = default;
};

struct MaterialDescription {
    std::vector<MaterialFeature> features; // sorted; a feature is on when its channel is there
    std::vector<MaterialFeature> depthOff; // features sent switched off: Height (owner, final)
    MaterialOverrides overrides;
    // The features the material has that its one surface model cannot show (for example sheen and clear coat
    // together). The link reports them as material_not_exact.
    std::vector<MaterialFeature> notCarried;

    bool operator==(const MaterialDescription&) const = default;
};

// Picks the one surface model a material shows: clear coat, then subsurface, then sheen, then standard, by which
// channels it has; the other two go to notCarried. Features come from the extra textures: emission, height,
// specular and specular tint (specular), transmission, subsurface and its radius, sheen with its tint and
// roughness, coat with its roughness and normal (clear_coat).
MaterialDescription describeMaterial(const ExportMaterial& material);

std::string_view surfaceModelName(SurfaceModel model);
std::string_view materialFeatureName(MaterialFeature feature);

// The file form: {"features", "depth_off", "overrides": {"blend", "model", "two_sided"}, "not_carried"}.
nlohmann::ordered_json materialDescriptionToJson(const MaterialDescription& description);

}
