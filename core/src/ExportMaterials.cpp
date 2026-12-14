#include "plynth/core/ExportMaterials.h"

#include "catalog/MapExtras.h"

#include "plynth/core/MaterialDescription.h"

#include "plynth/core/ExportJob.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetLight.h"
#include "plynth/core/catalog/MaterialCatalog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kChannelCount = 6;

// One texture channel: its name in the file and the word an export puts at the end of a texture's name.
struct Channel {
    const char* name;
    const char* word;
};

constexpr std::array<Channel, kChannelCount> kChannels{{{"base_color", "BaseColor"},
                                                        {"normal", "Normal"},
                                                        {"roughness", "Roughness"},
                                                        {"metallic", "Metallic"},
                                                        {"opacity", "Opacity"},
                                                        {"occlusion", "Occlusion"}}};

// Lower case copy of a text, for comparing names without case.
std::string lowered(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// True for a letter or digit of plain ASCII.
bool isAsciiAlnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// The text with every character other than a letter, digit or "_" as "_", the way the export names objects.
std::string sanitized(std::string_view text)
{
    std::string out;
    for (const char c : text) out.push_back(isAsciiAlnum(c) || c == '_' ? c : '_');
    return out;
}

// An id such as "oak_planks" as the export writes it in texture names: "OakPlanks".
std::string pascalCase(std::string_view text)
{
    std::string out;
    bool start = true;
    for (const char c : text) {
        if (!isAsciiAlnum(c)) {
            start = true;
            continue;
        }
        out.push_back(start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        start = false;
    }
    return out;
}

// A material name without the number Blender adds to a repeated name, such as ".001".
std::string withoutBlenderNumber(const std::string& name)
{
    if (name.size() > 4 && name[name.size() - 4] == '.' &&
        std::all_of(name.end() - 3, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return name.substr(0, name.size() - 4);
    }
    return name;
}

// True when a file name may stand in a texture entry: letters, digits, "_", "." and "-", not only dots.
bool isPlainFileName(std::string_view name)
{
    if (name.empty() || std::all_of(name.begin(), name.end(), [](char c) { return c == '.'; })) return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return isAsciiAlnum(c) || c == '_' || c == '-' || c == '.'; });
}

// The image of one channel of a built material.
const fs::path& channelSource(const BuiltMaterial& material, std::size_t channel)
{
    switch (channel) {
    case 0: return material.baseColor;
    case 1: return material.normal;
    case 2: return material.roughness;
    case 3: return material.metallic;
    case 4: return material.opacity;
    default: return material.occlusion;
    }
}

// The FBX slot name of a built material: the slot name of a built surface, or <Asset in PascalCase>_<material name>
// for furniture. The material name is the asset's own, number and all, so X and X.001 keep two slots (issue 284);
// a file without it gives the scene name without Blender's number.
std::string slotNameOf(const BuiltMaterial& m)
{
    if (m.asset.empty()) return sanitized(m.name);
    return pascalCase(m.asset) + "_" + sanitized(m.sourceName.empty() ? withoutBlenderNumber(m.name) : m.sourceName);
}

// A number held inside a range.
double clamped(double value, double low, double high)
{
    return std::min(high, std::max(low, value));
}

// What a built material is, with the key and texture owner that go with it.
struct Identity {
    std::string id;    // the same for slots that share one entry
    std::string key;   // the wanted key, before it is made unique
    std::string owner; // what the export's texture names start with after the prefix
};

// Works out the identity of a built material.
Identity identityOf(const BuiltMaterial& m, const std::string& slot)
{
    Identity identity;
    if (!m.asset.empty()) {
        identity.id = "a:" + slot;
        identity.key = slot;
        identity.owner = slot;
    } else if (!m.material.empty()) {
        identity.id = "m:" + m.material;
        identity.key = pascalCase(m.material);
        identity.owner = identity.key;
    } else if (!m.surface.empty()) {
        identity.id = "n:" + lowered(m.surface);
        identity.key = "Neutral_" + sanitized(m.surface);
        identity.owner = slot;
    } else {
        identity.id = "s:" + slot;
        identity.key = slot;
        identity.owner = slot;
    }
    return identity;
}

// A surface name as plain words: "Wall_Inside" as "wall inside".
std::string spaced(std::string_view text)
{
    std::string out;
    for (const char c : text) out.push_back(c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// Finds the texture of one channel among the export's textures, as "Textures/<file>". Empty when there is none.
std::string findTexture(const std::map<std::string, std::string>& copied, std::string_view prefix, const std::string& owner,
                        std::size_t channel)
{
    const std::string stem = std::string(prefix) + owner + "_" + kChannels[channel].word;
    if (const auto it = copied.find(lowered(stem)); it != copied.end()) return std::string(kExportTexturesFolder) + "/" + it->second;
    return {};
}

// Finds the texture of one extra channel (issue 167), named like the base ones: T_<Owner>_<Channel word>.
std::string findExtraTexture(const std::map<std::string, std::string>& copied, std::string_view prefix, const std::string& owner,
                             MapChannel channel)
{
    const std::string stem = std::string(prefix) + owner + "_" + pascalCase(mapChannelName(channel));
    if (const auto it = copied.find(lowered(stem)); it != copied.end()) return std::string(kExportTexturesFolder) + "/" + it->second;
    return {};
}

// Fills the extra textures and their numbers of an entry from the extra maps of a built material. A channel that
// has a texture already keeps it.
void fillExtraTextures(ExportMaterial& entry, const BuiltMaterial& m, const std::map<std::string, std::string>& copied,
                       std::string_view prefix, const std::string& owner)
{
    for (const auto& [channel, source] : m.extraMaps) {
        if (source.empty() || entry.extraTextures.count(channel) != 0) continue;
        const std::string found = findExtraTexture(copied, prefix, owner, channel);
        if (!found.empty()) entry.extraTextures[channel] = found;
    }
    if (!entry.extraTextures.empty() && !entry.surfaceValues) entry.surfaceValues = m.surfaceValues;
}

// Finds the packed occlusion, roughness and metallic image of an owner, as "Textures/<file>". Empty when there is none.
std::string findOrmTexture(const std::map<std::string, std::string>& copied, std::string_view prefix, const std::string& owner)
{
    const std::string stem = std::string(prefix) + owner + "_ORM";
    if (const auto it = copied.find(lowered(stem)); it != copied.end()) return std::string(kExportTexturesFolder) + "/" + it->second;
    return {};
}

// Empties the three maps a packed image replaces.
void dropPackedMaps(ExportMaterial& entry)
{
    if (entry.ormTexture.empty()) return;
    entry.textures[2].clear();
    entry.textures[3].clear();
    entry.textures[5].clear();
}

// Converts one sRGB value from 0 to 1 to linear, as Blender shows an sRGB picture.
double srgbToLinear(double value)
{
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

// The linear colour of the neutral glass look (surfaces.py "Glass", sRGB 0.80, 0.88, 0.92), as Blender shows it.
std::array<double, 3> neutralGlassColour()
{
    return {srgbToLinear(0.80), srgbToLinear(0.88), srgbToLinear(0.92)};
}

// Issue 182: puts the colour of each one colour picture of an entry into its value and drops the picture: base colour
// (made linear), roughness, metallic and opacity. A one colour occlusion picture of full white shows nothing and goes
// too. Pictures with detail, and the normal map, stay.
void applyTextureValues(ExportMaterial& entry, const std::map<std::string, std::vector<double>>& values)
{
    if (values.empty()) return;
    const std::string folder = std::string(kExportTexturesFolder) + "/";
    const auto valueOf = [&](std::size_t channel) -> const std::vector<double>* {
        const std::string& path = entry.textures[channel];
        if (path.size() <= folder.size() || path.compare(0, folder.size(), folder) != 0) return nullptr;
        const auto found = values.find(path.substr(folder.size()));
        return found == values.end() || found->second.size() < 3 ? nullptr : &found->second;
    };
    if (const std::vector<double>* v = valueOf(0)) {
        entry.baseColour = {srgbToLinear((*v)[0]), srgbToLinear((*v)[1]), srgbToLinear((*v)[2])};
        entry.textures[0].clear();
    }
    if (const std::vector<double>* v = valueOf(2)) {
        entry.roughness = (*v)[0];
        entry.textures[2].clear();
    }
    if (const std::vector<double>* v = valueOf(3)) {
        entry.metallic = (*v)[0];
        entry.textures[3].clear();
    }
    if (const std::vector<double>* v = valueOf(4)) {
        entry.opacity = (*v)[0];
        entry.textures[4].clear();
    }
    if (const std::vector<double>* v = valueOf(5)) {
        if ((*v)[0] >= 1.0 && (*v)[1] >= 1.0 && (*v)[2] >= 1.0) entry.textures[5].clear();
    }
}

// A text that may be empty, as text or null.
Json textOrNull(const std::string& text)
{
    return text.empty() ? Json(nullptr) : Json(text);
}

// Three numbers as a JSON list.
Json triple(const std::array<double, 3>& v)
{
    return Json::array({v[0], v[1], v[2]});
}

// Two numbers as a JSON list.
Json pair(const std::array<double, 2>& v)
{
    return Json::array({v[0], v[1]});
}

}

// Gives the name of a mapping in the file.
std::string_view materialMappingName(MaterialMapping mapping)
{
    return mapping == MaterialMapping::World ? "world" : "uv";
}

// Finds a mapping by its name in the file.
std::optional<MaterialMapping> materialMappingFromName(std::string_view name)
{
    if (name == "uv") return MaterialMapping::Uv;
    if (name == "world") return MaterialMapping::World;
    return std::nullopt;
}

// Gives the name of a blend in the file.
std::string_view materialBlendName(MaterialBlend blend)
{
    switch (blend) {
    case MaterialBlend::Opaque: return "opaque";
    case MaterialBlend::Masked: return "masked";
    case MaterialBlend::Translucent: return "translucent";
    }
    return "opaque";
}

// Works out the materials and slots of an export.
ExportMaterialSet exportMaterialSet(const std::vector<BuiltMaterial>& built, const std::vector<UsedPartSlot>& partSlots,
                                    const std::vector<PartSlot>& partInfo, const std::vector<std::string>& textures,
                                    std::string_view texturePrefix, const std::optional<LibraryPaths>& library,
                                    const ExportTextureFacts& facts)
{
    std::unique_ptr<MaterialCatalog> catalog;
    if (library) {
        Status opened;
        catalog = MaterialCatalog::open(*library, opened);
    }

    std::map<std::string, std::string> copied; // lower case file stem to the file name inside Textures/
    for (const std::string& file : textures) {
        if (!isPlainFileName(file)) continue;
        copied.emplace(lowered(pathToUtf8(pathFromUtf8(file).stem())), file);
    }
    // Issue 182: a picture written once for several materials is found by each one's own name too.
    for (const auto& [stem, file] : facts.names) {
        if (isPlainFileName(file)) copied.emplace(lowered(stem), file);
    }

    ExportMaterialSet set;
    std::map<std::string, std::size_t> byIdentity; // identity to its place in set.materials
    std::set<std::string> takenKeys;               // lower case
    std::map<std::string, std::string> keyOfSlot;  // built slot name to the key of its material
    std::set<std::string> takenSlots;              // lower case

    const auto uniqueKey = [&](const std::string& wanted) {
        const std::string key = wanted.empty() ? std::string("Material") : wanted;
        std::string candidate = key;
        for (int n = 2; !takenKeys.insert(lowered(candidate)).second; ++n) candidate = key + "_" + std::to_string(n);
        return candidate;
    };

    for (const BuiltMaterial& m : built) {
        const std::string slot = slotNameOf(m);
        if (slot.empty() || !takenSlots.insert(lowered(slot)).second) continue;
        const Identity identity = identityOf(m, slot);

        if (const auto found = byIdentity.find(identity.id); found != byIdentity.end()) {
            // Another slot of the same material shares the entry and fills in any texture it lacks.
            ExportMaterial& entry = set.materials[found->second];
            for (std::size_t channel = 0; channel < kChannelCount; ++channel) {
                if (!entry.textures[channel].empty() || channelSource(m, channel).empty()) continue;
                entry.textures[channel] = findTexture(copied, texturePrefix, identity.owner, channel);
            }
            if (entry.ormTexture.empty()) entry.ormTexture = findOrmTexture(copied, texturePrefix, identity.owner);
            dropPackedMaps(entry);
            fillExtraTextures(entry, m, copied, texturePrefix, identity.owner);
            applyTextureValues(entry, facts.values);
            keyOfSlot[slot] = entry.key;
            set.slotList.push_back({slot, entry.key, slot, std::nullopt});
            continue;
        }

        ExportMaterial entry;
        entry.material = m.asset.empty() ? m.material : std::string();
        entry.asset = m.asset;
        entry.surface = m.asset.empty() && m.material.empty() ? m.surface : std::string();

        std::optional<MaterialRecord> record;
        if (catalog && !entry.material.empty()) record = catalog->material(entry.material);
        const std::string plainName = withoutBlenderNumber(m.name);
        if (!entry.material.empty()) {
            entry.materialClass = record ? record->materialClass : guessMaterialClass(entry.material, {}, {});
            entry.name = record && !record->name.empty() ? record->name : entry.material;
        } else if (!entry.asset.empty()) {
            entry.materialClass = guessMaterialClass(plainName, {}, {});
            entry.name = plainName;
        } else if (!entry.surface.empty()) {
            entry.materialClass = neutralSurfaceClass(entry.surface);
            entry.name = "Neutral " + spaced(entry.surface);
        } else if (m.emissionColour) {
            entry.materialClass = MaterialClass::Light;
            entry.name = plainName.empty() ? slot : plainName;
        } else {
            entry.materialClass = guessMaterialClass(plainName, {}, {});
            entry.name = plainName.empty() ? slot : plainName;
        }

        // Issues 185 and 191: glass by its mark, its neutral surface, its catalog class or a transmission map. An
        // asset or hand made material is never glass by its name alone, so glass named Material.002 is glass and an
        // opaque material named Glass is not.
        const auto transmission = m.extraMaps.find(MapChannel::Transmission);
        const bool transmissionMap = transmission != m.extraMaps.end() && !transmission->second.empty();
        const bool catalogGlass = !entry.material.empty() && entry.materialClass == MaterialClass::Glass;
        const bool glass = m.glass || lowered(entry.surface) == "glass" || catalogGlass || transmissionMap;
        if (glass) entry.materialClass = MaterialClass::Glass;
        else if (entry.material.empty() && entry.surface.empty() && entry.materialClass == MaterialClass::Glass) {
            entry.materialClass = MaterialClass::Other;
        }
        for (std::size_t channel = 0; channel < kChannelCount; ++channel) {
            if (channelSource(m, channel).empty()) continue;
            entry.textures[channel] = findTexture(copied, texturePrefix, identity.owner, channel);
        }
        entry.ormTexture = findOrmTexture(copied, texturePrefix, identity.owner);
        dropPackedMaps(entry);
        fillExtraTextures(entry, m, copied, texturePrefix, identity.owner);
        entry.baseColour = glass ? neutralGlassColour() : std::array<double, 3>{0.8, 0.8, 0.8};
        entry.roughness = glass ? 0.05 : 0.5;
        entry.metallic = 0.0;
        entry.opacity = glass ? 0.25 : 1.0;
        const bool opacityMap = !entry.textures[4].empty();
        // A model file that calls an asset's material blended (glTF alphaMode BLEND) gets it faded, not cut out.
        const bool faded = !entry.asset.empty() && m.source.alphaMode == "blend";
        if (opacityMap && (glass || faded)) entry.blend = MaterialBlend::Translucent;
        else if (glass && entry.opacity < 1.0) entry.blend = MaterialBlend::Translucent;
        else if (opacityMap) entry.blend = MaterialBlend::Masked;
        else entry.blend = MaterialBlend::Opaque;
        // A cut-out material of a library asset is a thin card seen from both sides (leaves, lace, a fence, hair),
        // and a model file has no word for that except glTF, so it shows both sides, as it does in Blender.
        // The model file's own word for two sides (glTF doubleSided) counts for an opaque material too.
        const bool bothSides = !entry.asset.empty() && m.source.twoSided;
        entry.twoSided = glass || bothSides || (!entry.asset.empty() && entry.blend == MaterialBlend::Masked);
        applyTextureValues(entry, facts.values);
        // An opacity picture of one colour all over became a number. A cut-out has nothing to cut then: fully
        // opaque is plain opaque, and an even part opacity (a sheer curtain) can only be shown blended.
        if (entry.blend == MaterialBlend::Masked && entry.textures[4].empty()) {
            entry.blend = entry.opacity >= 0.999 ? MaterialBlend::Opaque : MaterialBlend::Translucent;
            if (entry.blend == MaterialBlend::Opaque) entry.twoSided = glass || bothSides;
        } else if (faded && !glass && entry.textures[4].empty() && entry.opacity >= 0.999) {
            entry.blend = MaterialBlend::Opaque;
        }
        if (!entry.asset.empty() && entry.blend == MaterialBlend::Masked) {
            entry.opacityClip = m.source.alphaMode == "mask" && m.source.alphaCutoff ? *m.source.alphaCutoff : kAssetOpacityClip;
        }

        if (m.tileSize) entry.settings.worldTileSize = {m.tileSize->width, m.tileSize->height};
        else if (record) entry.settings.worldTileSize = {record->tileSize.width, record->tileSize.height};
        if (m.emissionColour) {
            const std::array<double, 3>& colour = *m.emissionColour;
            entry.settings.emissiveColour = std::array<double, 3>{clamped(colour[0], 0.0, 1.0), clamped(colour[1], 0.0, 1.0),
                                                                  clamped(colour[2], 0.0, 1.0)};
            entry.settings.emissiveStrength = clamped(m.emissionStrength, 0.0, m.glowFollowsLights ? kMaxGlowNits : 1000.0);
            entry.settings.emissiveFollowsLights = m.glowFollowsLights;
        }

        entry.key = uniqueKey(identity.key);
        byIdentity[identity.id] = set.materials.size();
        keyOfSlot[slot] = entry.key;
        set.slotList.push_back({slot, entry.key, slot, std::nullopt});
        set.materials.push_back(std::move(entry));
    }

    // The worker reports only the slots of meshes that stay in the group files, so a door leaf or window sash
    // held apart in its own file would lose its slot. Every planned fill slot of an opening that has a reported
    // fill slot is listed too, so the file names every slot the export writes.
    std::vector<UsedPartSlot> allParts = partSlots;
    {
        std::set<std::string> reported;
        std::set<std::string> openings; // floor and opening id of the reported fill slots
        for (const UsedPartSlot& used : partSlots) {
            reported.insert(lowered(sanitized(used.name)));
            for (const PartSlot& info : partInfo) {
                if (info.name == used.name && info.kind == PartKind::Fill) openings.insert(info.floor + "/" + info.planId);
            }
        }
        for (const PartSlot& info : partInfo) {
            if (info.kind != PartKind::Fill || info.match.slot.empty()) continue;
            if (openings.count(info.floor + "/" + info.planId) == 0) continue;
            if (!reported.insert(lowered(sanitized(info.name))).second) continue;
            allParts.push_back({info.name, info.match.slot, info.object, info.label});
        }
    }

    // A part slot shows the material of the shared slot it came from.
    for (const UsedPartSlot& used : allParts) {
        const std::string slot = sanitized(used.name);
        if (slot.empty() || !takenSlots.insert(lowered(slot)).second) continue;
        const std::string base = sanitized(used.base);
        std::string key;
        if (const auto it = keyOfSlot.find(base); it != keyOfSlot.end()) {
            key = it->second;
        } else {
            // The shared slot is not among the built materials, so its part slots get one neutral entry of class other.
            const std::string id = "s:" + base;
            if (const auto found = byIdentity.find(id); found != byIdentity.end()) {
                key = set.materials[found->second].key;
            } else {
                ExportMaterial entry;
                entry.key = uniqueKey(base);
                entry.name = base;
                entry.materialClass = MaterialClass::Other;
                byIdentity[id] = set.materials.size();
                key = entry.key;
                set.materials.push_back(std::move(entry));
            }
        }
        ExportSlot out{slot, key, base, std::nullopt};
        for (const PartSlot& info : partInfo) {
            if (info.name == used.name) {
                out.part = info;
                break;
            }
        }
        set.slotList.push_back(std::move(out));
    }

    std::sort(set.materials.begin(), set.materials.end(), [](const ExportMaterial& a, const ExportMaterial& b) { return a.key < b.key; });
    std::sort(set.slotList.begin(), set.slotList.end(), [](const ExportSlot& a, const ExportSlot& b) { return a.slot < b.slot; });
    return set;
}

// Writes the set in the file form.
Json exportMaterialsToJson(const ExportMaterialSet& set, std::string_view building)
{
    Json json = Json::object();
    json["format"] = std::string(kExportMaterialsFormat);
    json["version"] = kExportMaterialsVersion;
    json["building"] = std::string(building);

    std::set<MaterialClass> used;
    for (const ExportMaterial& m : set.materials) used.insert(m.materialClass);
    Json classes = Json::array();
    for (const MaterialClass c : allMaterialClasses()) {
        if (used.count(c) == 0) continue;
        classes.push_back(Json{{"id", std::string(materialClassName(c))}, {"name", std::string(materialClassLabel(c))}});
    }
    json["classes"] = std::move(classes);

    Json materials = Json::array();
    for (const ExportMaterial& m : set.materials) {
        Json textures = Json::object();
        for (std::size_t i = 0; i < kChannelCount; ++i) textures[kChannels[i].name] = textOrNull(m.textures[i]);
        textures["orm"] = textOrNull(m.ormTexture);
        for (const MapChannel channel : extraMapChannels()) {
            const auto found = m.extraTextures.find(channel);
            if (found != m.extraTextures.end() && !found->second.empty()) textures[std::string(mapChannelName(channel))] = found->second;
        }
        Json values = Json::object();
        values["base_color"] = triple(m.baseColour);
        values["roughness"] = m.roughness;
        values["metallic"] = m.metallic;
        values["opacity"] = m.opacity;
        const MaterialSettings& s = m.settings;
        Json emissive = nullptr;
        if (s.emissiveColour) emissive = Json{{"colour", triple(*s.emissiveColour)}, {"strength", s.emissiveStrength}};
        if (s.emissiveColour && s.emissiveFollowsLights) emissive["follows_lights"] = true;
        Json settings = Json::object();
        settings["mapping"] = std::string(materialMappingName(s.mapping));
        settings["tiling"] = pair(s.tiling);
        settings["offset"] = pair(s.offset);
        settings["rotation"] = s.rotation;
        settings["world_tile_size"] = pair(s.worldTileSize);
        settings["tint"] = triple(s.tint);
        settings["roughness_scale"] = s.roughnessScale;
        settings["metallic_scale"] = s.metallicScale;
        settings["normal_strength"] = s.normalStrength;
        settings["occlusion_strength"] = s.occlusionStrength;
        settings["emissive"] = std::move(emissive);
        if (s.breakup) settings["breakup"] = Json{{"macro", s.breakup->macro}, {"detail_normal", s.breakup->detailNormal}};

        Json entry = Json::object();
        entry["key"] = m.key;
        entry["material"] = textOrNull(m.material);
        entry["asset"] = textOrNull(m.asset);
        entry["surface"] = textOrNull(m.surface);
        entry["name"] = m.name;
        entry["class"] = std::string(materialClassName(m.materialClass));
        entry["blend"] = std::string(materialBlendName(m.blend));
        entry["two_sided"] = m.twoSided;
        if (m.opacityClip) entry["opacity_clip"] = *m.opacityClip;
        entry["textures"] = std::move(textures);
        entry["values"] = std::move(values);
        entry["settings"] = std::move(settings);
        if (!m.extraTextures.empty()) {
            if (m.surfaceValues) {
                Json numbers = mapextras::surfaceToJson(*m.surfaceValues, [&](MapChannel channel) {
                    const auto found = m.extraTextures.find(channel);
                    return found != m.extraTextures.end() && !found->second.empty();
                });
                if (!numbers.is_null()) entry["surface_values"] = std::move(numbers);
            }
            entry["description"] = materialDescriptionToJson(describeMaterial(m));
        }
        if (m.library) {
            entry["library"] = Json{{"kind", std::string(libraryEntryKindName(m.library->kind))}, {"id", m.library->id}, {"key", m.library->key}};
        }
        if (!m.textureHashes.empty()) {
            Json hashes = Json::object();
            for (const auto& [channel, hash] : m.textureHashes) hashes[channel] = hash;
            entry["texture_hashes"] = std::move(hashes);
        }
        materials.push_back(std::move(entry));
    }
    json["materials"] = std::move(materials);

    Json slots = Json::array();
    for (const ExportSlot& slot : set.slotList) {
        Json part = nullptr;
        if (slot.part) {
            const PartSlot& p = *slot.part;
            part = Json::object();
            part["kind"] = std::string(partKindName(p.kind));
            part["object"] = p.object;
            part["floor"] = textOrNull(p.floor);
            part["plan_id"] = textOrNull(p.planId);
            if (p.kind == PartKind::WallFace && p.match.side) part["side"] = *p.match.side == WallSide::Left ? "left" : "right";
            part["label"] = p.label;
        }
        slots.push_back(Json{{"slot", slot.slot}, {"material", slot.material}, {"base", slot.base}, {"part", std::move(part)}});
    }
    json["slots"] = std::move(slots);
    if (set.weathering) {
        const Weathering& w = *set.weathering;
        json["weathering"] = Json{{"amount", w.amount}, {"dirt_height", w.dirtHeight}, {"streaks", w.streaks},
                                  {"edge_wear", w.edgeWear}, {"seed", w.seed}};
    }
    return json;
}

// An opaque building surface that does not glow and is not glass or light.
bool takesTilingBreakup(const ExportMaterial& material)
{
    return material.asset.empty() && material.blend == MaterialBlend::Opaque && !material.settings.emissiveColour &&
           material.materialClass != MaterialClass::Glass && material.materialClass != MaterialClass::Light;
}

// Copies the weathering and marks the breakup materials.
void applyLookSettings(ExportMaterialSet& set, const LookSettings& look)
{
    set.weathering = look.weathering;
    for (ExportMaterial& m : set.materials) {
        if (look.tilingBreakup && takesTilingBreakup(m)) {
            m.settings.breakup = MaterialBreakup{};
        } else {
            m.settings.breakup.reset();
        }
    }
}

}
