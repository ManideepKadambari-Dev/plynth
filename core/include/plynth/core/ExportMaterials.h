#pragma once

#include "Build.h"
#include "Library.h"
#include "LibraryRef.h"
#include "LookSettings.h"
#include "PartSlots.h"
#include "Status.h"
#include "catalog/MaterialClass.h"
#include "catalog/MaterialMaps.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The materials of an export, written engine neutral (issue 71) and used by every engine link, so each engine
// makes the same materials with the same settings. Every export (both profiles) writes
//   export/<Stem>_materials.json   schema/export-materials.schema.json
// with one entry per Plynth material, its class, its textures, its blend and the adjustable settings below, and
// one entry per slot of the exported meshes saying which material it shows. Core writes it from
// build/materials.json, the worker's texture list and part slots and the library; a blocked export leaves the old
// one, an export that writes removes nothing else.

inline constexpr std::string_view kExportMaterialsSuffix = "_materials.json";
inline constexpr std::string_view kExportMaterialsFormat = "plynth-export-materials";
inline constexpr int kExportMaterialsVersion = 1;

// How a material is laid on a surface.
enum class MaterialMapping {
    Uv,    // "uv": the mesh's UVs (Plynth's UVs are metres divided by the tile size)
    World, // "world": projected from world position, worldTileSize metres per tile, for surfaces whose UVs
           // the user wants to ignore; off by default
};

std::string_view materialMappingName(MaterialMapping mapping);
std::optional<MaterialMapping> materialMappingFromName(std::string_view name);

// Tiling breakup of one material (#119): the engine parent's macro colour variation and detail normal, both read
// from world position, so repeats of a large tiled surface do not show. Strengths from 0 to 1.
struct MaterialBreakup {
    double macro = 0.3;
    double detailNormal = 0.4;

    bool operator==(const MaterialBreakup&) const = default;
};

// The settings every engine material exposes, with Plynth's values. The defaults change nothing: the material
// looks as it does in Blender.
struct MaterialSettings {
    MaterialMapping mapping = MaterialMapping::Uv;
    std::array<double, 2> tiling{1.0, 1.0};   // U and V scale on top of the UVs
    std::array<double, 2> offset{0.0, 0.0};   // in tiles
    double rotation = 0.0;                    // degrees
    std::array<double, 2> worldTileSize{1.0, 1.0}; // metres; the material's tile size, 1 m for neutral looks
    std::array<double, 3> tint{1.0, 1.0, 1.0};     // multiplies the base colour, linear
    double roughnessScale = 1.0;
    double metallicScale = 1.0;
    double normalStrength = 1.0;
    double occlusionStrength = 1.0;
    // Glow: the light strip look has it, from build/materials.json "emission"; empty for everything else.
    std::optional<std::array<double, 3>> emissiveColour; // linear
    double emissiveStrength = 0.0;                       // Blender's emission strength
    // Issue 290: the glow of a lamp asset's bulb in a library export. emissiveStrength is then in nits and the engine
    // scales it with its level's light scale, as it scales the lights ("follows_lights": true, written only when set).
    bool emissiveFollowsLights = false;
    // Set by applyLookSettings for the materials that take tiling breakup; empty for everything else.
    std::optional<MaterialBreakup> breakup;

    bool operator==(const MaterialSettings&) const = default;
};

enum class MaterialBlend { Opaque, Masked, Translucent }; // "opaque", "masked", "translucent"

std::string_view materialBlendName(MaterialBlend blend);

// The opacity level a cut-out of a library asset is cut at when its model file names none. Blender shows such a
// map blended, where a pixel covers what is behind it by its opacity, so the edge sits at one half; that is also
// glTF's own default.
inline constexpr double kAssetOpacityClip = 0.5;

// One Plynth material of an export.
struct ExportMaterial {
    std::string key;         // unique in the export, PascalCase: the catalog id (OakPlanks), Neutral_<Surface>,
                             // <Asset>_<material name> for furniture, or the slot name for anything else;
                             // with _TwoSided added for the two sided copy when one material is used both ways
    std::string material;    // the catalog id; empty for a neutral look, furniture and hand made materials
    std::string asset;       // the asset id for furniture; empty otherwise
    std::string surface;     // the neutral surface; empty otherwise
    std::string name;        // for people: the catalog name, "Neutral glass", the material name
    MaterialClass materialClass = MaterialClass::Other;
    MaterialBlend blend = MaterialBlend::Opaque; // as UnrealLink.h worked it out: translucent for glass with
                                                 // opacity, masked for other opacity, opaque otherwise; an opacity
                                                 // picture of one colour is translucent below 1 and opaque at 1
    bool twoSided = false; // glass, the cut-out (masked) materials of library assets, and an asset material
                           // whose model file says it shows both sides
    // For a masked material of a library asset: the opacity level it is cut at, "opacity_clip" in the file. The
    // model file's own cutoff when it names one, else kAssetOpacityClip. Empty for every other material, and the
    // engine then uses its own level.
    std::optional<double> opacityClip;
    // Texture file per channel, relative to the export folder ("Textures/OakPlanks_BaseColor.jpg"), empty when
    // there is none. Channels as MaterialMaps.h.
    std::array<std::string, 6> textures;
    std::string ormTexture; // "Textures/T_OakPlanks_ORM.png" when the export packed this material's occlusion,
                            // roughness and metallic maps into one image (R, G, B); those three are then empty
    // Issue 167: texture file per extra channel (MaterialMaps.h), written as optional keys of "textures" by channel
    // name, like "orm", only when set. Names T_<Material>_<Channel>.png.
    std::map<MapChannel, std::string> extraTextures;
    // The numbers that go with the extra textures, written as "surface_values" only when there are extra textures.
    // (Not "surface": that key is the neutral surface name above.)
    std::optional<MaterialSurface> surfaceValues;
    // The library item this entry stands for, written as "library" only when set (EngineLibrary.h).
    std::optional<LibraryRef> library;
    // The content hash of each texture of the entry, 16 hex digits, by channel name ("base_color", "orm", an extra
    // channel), written as "texture_hashes" only when not empty. Filled by the export from the files it copies.
    std::map<std::string, std::string> textureHashes;
    std::array<double, 3> baseColour{0.8, 0.8, 0.8}; // used without a base colour texture
    double roughness = 0.5;
    double metallic = 0.0;
    double opacity = 1.0;
    MaterialSettings settings;

    bool operator==(const ExportMaterial&) const = default;
};

// One slot of the exported meshes.
struct ExportSlot {
    std::string slot;        // the FBX material name: a part slot or a shared one
    std::string material;    // ExportMaterial::key
    std::string base;        // the shared slot it came from; equal to slot when it is not a part slot
    std::optional<PartSlot> part; // what the slot stands for; empty when it is not a part slot

    bool operator==(const ExportSlot&) const = default;
};

struct ExportMaterialSet {
    std::vector<ExportMaterial> materials; // sorted by key
    std::vector<ExportSlot> slotList;        // sorted by slot
    // The project's weathering (LookSettings.h), for the engine parents that blend the build's Plynth_Weathering
    // vertex colours; empty when the project has none.
    std::optional<Weathering> weathering;

    bool operator==(const ExportMaterialSet&) const = default;
};

// Issue 182. What the export did with its pictures, from the worker's result (ExportWorkerOutput): pictures of
// equal content written once, by the file name stem a material's channel wanted (with the profile's prefix), and
// pictures of one colour by file inside Textures/, with that colour as the file stores it.
struct ExportTextureFacts {
    std::map<std::string, std::string> names;
    std::map<std::string, std::vector<double>> values;
};

// Works out the set: each built material (build/materials.json) whose slot, or a part slot of it, is in the
// export, with its class (the library's info.json class when the library is given and has the material, else
// guessMaterialClass of the catalog id, the asset material name, or neutralSurfaceClass), its textures as the
// worker named them (textures, file names inside Textures/, with the profile's prefix) and its settings (tile
// size as worldTileSize, emission for the light strip). Slots of the same material share one entry. A worker
// texture named <prefix><owner>_ORM.<ext> fills ormTexture and empties the occlusion, roughness and metallic maps.
// partSlots is the worker's used part slots; textures its texture list. A slot whose material is not found gets
// a neutral entry of class other. facts names the merged pictures, so every material finds its file, and turns a
// one colour picture of base colour, roughness, metallic or opacity into the entry's value (base colour made linear)
// and drops a one colour occlusion picture of full white, which shows nothing. A material is glass by its glass mark
// (BuiltMaterial::glass), its neutral surface, its catalog class or a transmission map, never by an asset
// material's name (issues 185 and 191); glass without a base colour picture takes the linear colour of the neutral
// glass look, as Blender shows it.
ExportMaterialSet exportMaterialSet(const std::vector<BuiltMaterial>& built,
                                    const std::vector<UsedPartSlot>& partSlots,
                                    const std::vector<PartSlot>& partInfo,
                                    const std::vector<std::string>& textures, std::string_view texturePrefix,
                                    const std::optional<LibraryPaths>& library, const ExportTextureFacts& facts = {});

// True when a material takes tiling breakup: an opaque building surface that does not glow and is not glass, so
// not furniture or other placed assets.
bool takesTilingBreakup(const ExportMaterial& material);

// Puts the project's look into the set: the weathering, and breakup on every material that takes it when tiling
// breakup is on. With the default look the set is unchanged.
void applyLookSettings(ExportMaterialSet& set, const LookSettings& look);

// The file form, schema/export-materials.schema.json. "weathering", a material's "settings.breakup" and the keys
// of issues 167 and 168 ("textures" extra channels, "surface_values", "description" from describeMaterial,
// "library", "texture_hashes") are written only when set. Paths relative to the export folder, forward slashes.
Json exportMaterialsToJson(const ExportMaterialSet& set, std::string_view building);

}
