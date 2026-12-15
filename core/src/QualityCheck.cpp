#include "plynth/core/QualityCheck.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/MaterialInfo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Texture channels in the order of ExportMaterial::textures and their names in the materials file.
constexpr std::size_t kBaseColour = 0;
constexpr std::size_t kNormal = 1;
constexpr std::size_t kRoughness = 2;
constexpr std::size_t kMetallic = 3;
constexpr std::size_t kOcclusion = 5;
constexpr std::array<const char*, 6> kChannelNames{"base_color", "normal", "roughness", "metallic", "opacity", "occlusion"};

// The most names one finding lists before it says how many more there are.
constexpr std::size_t kNamesShown = 5;

constexpr std::string_view kNoExport = "There is no export yet. Export the project first.";

// Makes one finding.
ScoreFinding finding(std::string code, std::string severity, std::string message, std::string fix)
{
    return ScoreFinding{std::move(code), std::move(severity), std::move(message), std::move(fix)};
}

// Warning for a count over its limit, error when it is more than twice the limit.
std::string overSeverity(long long value, long long limit)
{
    return value > limit * 2 ? "error" : "warning";
}

// The file name at the end of a path written with forward or back slashes.
std::string fileName(std::string_view path)
{
    const std::size_t cut = path.find_last_of("/\\");
    return std::string(cut == std::string_view::npos ? path : path.substr(cut + 1));
}

// "1 texture" or "3 textures".
std::string counted(long long count, std::string_view one, std::string_view many)
{
    return std::to_string(count) + " " + std::string(count == 1 ? one : many);
}

// A number with one decimal, without a trailing ".0".
std::string oneDecimal(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f", value);
    std::string number = text;
    if (number.size() > 2 && number.compare(number.size() - 2, 2, ".0") == 0) number.resize(number.size() - 2);
    return number;
}

// A triangle count in plain words: millions with one decimal, thousands, or the number itself below 1000.
std::string triangleWords(long long count)
{
    if (count >= 1000000) return oneDecimal(static_cast<double>(count) / 1000000.0) + " million";
    if (count >= 1000) return std::to_string((count + 500) / 1000) + " thousand";
    return std::to_string(count);
}

// Memory in plain words: "1.4 GB" or "340 MB", at least "1 MB".
std::string memoryWords(long long bytes)
{
    constexpr long long kMb = 1024LL * 1024LL;
    if (bytes >= 1024LL * kMb) return oneDecimal(static_cast<double>(bytes) / static_cast<double>(1024LL * kMb)) + " GB";
    return std::to_string(std::max(1LL, (bytes + kMb / 2) / kMb)) + " MB";
}

// Names as one phrase: the first few joined with ", " and how many more there are.
std::string listed(const std::vector<std::string>& names)
{
    std::string out;
    for (std::size_t i = 0; i < names.size() && i < kNamesShown; ++i) {
        if (!out.empty()) out += ", ";
        out += names[i];
    }
    if (names.size() > kNamesShown) out += " and " + std::to_string(names.size() - kNamesShown) + " more";
    return out;
}

// The name a person reads for a material: its name, or its key when it has none.
const std::string& shownName(const ExportMaterial& m)
{
    return m.name.empty() ? m.key : m.name;
}

// True for a material that is meant to have no maps: glass, see through materials and the glowing light strip.
bool needsNoMaps(const ExportMaterial& m)
{
    return m.materialClass == MaterialClass::Glass || m.blend == MaterialBlend::Translucent ||
           m.settings.emissiveColour.has_value();
}

// True when a material has at least one texture.
bool hasTextures(const ExportMaterial& m)
{
    return !m.ormTexture.empty() ||
           std::any_of(m.textures.begin(), m.textures.end(), [](const std::string& t) { return !t.empty(); });
}

// True when two materials look the same: everything but their key, name and catalog id is equal.
bool sameLook(const ExportMaterial& a, const ExportMaterial& b)
{
    ExportMaterial left = a;
    ExportMaterial right = b;
    left.key.clear();
    left.name.clear();
    left.material.clear();
    right.key.clear();
    right.name.clear();
    right.material.clear();
    return left == right;
}

// Pixels of one texture of the export.
long long pixelsOf(const ExportTextureOutput& t)
{
    return static_cast<long long>(t.width) * static_cast<long long>(t.height);
}

// "8192 by 8192".
std::string sizeWords(int width, int height)
{
    return std::to_string(width) + " by " + std::to_string(height);
}

// The rank of a severity: errors first, then warnings, then information.
int severityRank(const std::string& severity)
{
    if (severity == "error") return 0;
    if (severity == "warning") return 1;
    return 2;
}

// What the textures take in memory, always information.
void addTextureMemory(std::vector<ScoreFinding>& out, const ExportBudgetReport& measure, const QualityTarget& target)
{
    if (measure.textures.empty()) return;
    long long memory = 0;
    const ExportTextureOutput* largest = nullptr;
    for (const ExportTextureOutput& t : measure.textures) {
        memory += textureMemoryBytes(pixelsOf(t));
        if (largest == nullptr || pixelsOf(t) > pixelsOf(*largest)) largest = &t;
    }
    std::string message = "Textures take about " + memoryWords(memory) + " of engine memory before compression: " +
                          counted(static_cast<long long>(measure.textures.size()), "texture", "textures") +
                          ", the largest " + sizeWords(largest->width, largest->height) + ".";
    if (!target.textureSize) message += " This target keeps every texture at full size.";
    if (measure.ormSavedBytes > 0) message += " Packing saved " + memoryWords(measure.ormSavedBytes) + ".";
    out.push_back(finding("texture_memory", "info", std::move(message), ""));
}

// The last export was made for another target.
void addOtherTarget(std::vector<ScoreFinding>& out, const ExportBudgetReport& measure, const QualityTarget& target)
{
    if (measure.target.empty() || measure.target == target.id) return;
    const QualityTarget* made = findQualityTarget(measure.target);
    const std::string madeName = made != nullptr ? made->name : measure.target;
    out.push_back(finding("other_target", "info",
                          "The last export was made for the target " + madeName + ", not " + target.name + ".",
                          "Pick " + target.name + " as the quality target and export again, so its sizes and packing "
                          "apply."));
}

// Separate occlusion, roughness and metallic maps that could be packed into one picture without loss.
void addPackOrm(std::vector<ScoreFinding>& out, const ExportMaterialSet& materials,
                const std::map<std::string, const ExportTextureOutput*>& textures, const QualityTarget& target)
{
    std::vector<std::string> names;
    long long saved = 0;
    for (const ExportMaterial& m : materials.materials) {
        if (!m.ormTexture.empty()) continue;
        int maps = 0;
        long long memory = 0;
        long long largest = 0;
        for (const std::size_t channel : {kOcclusion, kRoughness, kMetallic}) {
            if (m.textures[channel].empty()) continue;
            ++maps;
            const auto found = textures.find(fileName(m.textures[channel]));
            if (found == textures.end()) continue;
            const long long pixels = pixelsOf(*found->second);
            memory += textureMemoryBytes(pixels);
            largest = std::max(largest, pixels);
        }
        if (maps < 2) continue;
        names.push_back(shownName(m));
        saved += std::max(0LL, memory - textureMemoryBytes(largest));
    }
    if (names.empty()) return;
    std::string message = counted(static_cast<long long>(names.size()), "material keeps", "materials keep") +
                          " occlusion, roughness and metallic as separate maps: " + listed(names) + ".";
    if (saved > 0) message += " Packing them would save about " + memoryWords(saved) + " of engine memory.";
    out.push_back(finding("pack_orm", target.packOrm ? "warning" : "info", std::move(message),
                          "Pack them without loss: tick \"Pack occlusion, roughness and metallic into one image\" in "
                          "the Export window or run 'plynth export --pack-orm'. Every map keeps its full size."));
}

// True when two files hold the same bytes. A file that cannot be read is never the same as another.
bool sameBytes(const fs::path& a, const fs::path& b)
{
    std::ifstream left(a, std::ios::binary);
    std::ifstream right(b, std::ios::binary);
    if (!left || !right) return false;
    constexpr std::size_t kBlock = 1 << 20;
    std::string one(kBlock, '\0');
    std::string two(kBlock, '\0');
    while (true) {
        left.read(one.data(), static_cast<std::streamsize>(kBlock));
        right.read(two.data(), static_cast<std::streamsize>(kBlock));
        const std::streamsize got = left.gcount();
        if (got != right.gcount()) return false;
        if (got == 0) return left.eof() && right.eof();
        if (one.compare(0, static_cast<std::size_t>(got), two, 0, static_cast<std::size_t>(got)) != 0) return false;
        if (left.eof() || right.eof()) return left.eof() && right.eof();
    }
}

// Splits files of one size into groups whose bytes are equal, keeping only groups of two or more. Files are read
// from the export's Textures folder; one that cannot be read joins no group.
std::vector<std::vector<std::string>> equalFiles(const fs::path& folder, const std::vector<std::string>& files)
{
    std::vector<std::vector<std::string>> groups;
    for (const std::string& file : files) {
        const fs::path path = folder / pathFromUtf8(file);
        std::error_code error;
        if (!fs::is_regular_file(path, error)) continue;
        bool placed = false;
        for (std::vector<std::string>& group : groups) {
            if (sameBytes(folder / pathFromUtf8(group.front()), path)) {
                group.push_back(file);
                placed = true;
                break;
            }
        }
        if (!placed) groups.push_back({file});
    }
    std::erase_if(groups, [](const std::vector<std::string>& group) { return group.size() < 2; });
    return groups;
}

// Textures whose files hold the same bytes, copies of one picture (issue 189: by content, not by size). Only files
// of the same size and byte count are compared, so most are never read.
void addDuplicateTextures(std::vector<ScoreFinding>& out, const ExportReport& report)
{
    const ExportBudgetReport& measure = report.budget;
    if (report.texturesFolder.empty()) return;
    std::map<std::tuple<int, int, long long>, std::vector<std::string>> candidates;
    for (const ExportTextureOutput& t : measure.textures) {
        if (t.bytes <= 0) continue;
        candidates[std::make_tuple(t.width, t.height, t.bytes)].push_back(t.file);
    }
    std::vector<std::string> pairs;
    long long copies = 0;
    long long saved = 0;
    for (auto& [size, list] : candidates) {
        if (list.size() < 2) continue;
        std::sort(list.begin(), list.end());
        for (const std::vector<std::string>& files : equalFiles(report.texturesFolder, list)) {
            std::string phrase;
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (i > 0) phrase += i + 1 == files.size() ? " and " : ", ";
                phrase += files[i];
            }
            pairs.push_back(std::move(phrase));
            const long long extra = static_cast<long long>(files.size()) - 1;
            copies += extra;
            saved += extra * textureMemoryBytes(static_cast<long long>(std::get<0>(size)) * std::get<1>(size));
        }
    }
    if (pairs.empty()) return;
    std::sort(pairs.begin(), pairs.end());
    std::string message = counted(copies, "texture is", "textures are") + " a copy of another, byte for byte: ";
    for (std::size_t i = 0; i < pairs.size() && i < kNamesShown; ++i) {
        if (i > 0) message += "; ";
        message += pairs[i];
    }
    if (pairs.size() > kNamesShown) message += "; and " + std::to_string(pairs.size() - kNamesShown) + " more";
    message += ".";
    out.push_back(finding("duplicate_textures", "info", std::move(message),
                          "Use one picture for every material that shows it. It saves about " + memoryWords(saved) +
                          " and changes nothing in the look."));
}

// Materials that look the same and could be one.
void addShareMaterials(std::vector<ScoreFinding>& out, const ExportMaterialSet& materials)
{
    const std::vector<ExportMaterial>& list = materials.materials;
    std::vector<bool> grouped(list.size(), false);
    std::vector<std::string> groups;
    long long extra = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (grouped[i]) continue;
        std::vector<std::string> names{shownName(list[i])};
        for (std::size_t j = i + 1; j < list.size(); ++j) {
            if (grouped[j] || !sameLook(list[i], list[j])) continue;
            grouped[j] = true;
            names.push_back(shownName(list[j]));
        }
        if (names.size() < 2) continue;
        extra += static_cast<long long>(names.size()) - 1;
        std::string phrase;
        for (std::size_t k = 0; k < names.size(); ++k) {
            if (k > 0) phrase += k + 1 == names.size() ? " and " : ", ";
            phrase += names[k];
        }
        groups.push_back(std::move(phrase));
    }
    if (groups.empty()) return;
    std::string message = counted(extra, "material shows", "materials show") +
                          " the same maps and values as another: ";
    for (std::size_t i = 0; i < groups.size() && i < kNamesShown; ++i) {
        if (i > 0) message += "; ";
        message += groups[i];
    }
    if (groups.size() > kNamesShown) message += "; and " + std::to_string(groups.size() - kNamesShown) + " more";
    message += ".";
    out.push_back(finding("share_materials", "info", std::move(message),
                          "Give those parts one shared material. It saves a slot on each mesh and changes nothing in "
                          "the look."));
}

// More building materials than the target allows.
void addMaterialCount(std::vector<ScoreFinding>& out, const ExportBudgetReport& measure,
                      const ExportMaterialSet& materials, const QualityTarget& target)
{
    if (measure.materials <= target.materials) return;
    std::map<std::string, int> slotsOf;
    for (const ExportSlot& slot : materials.slotList) ++slotsOf[slot.material];
    std::vector<std::pair<int, std::string>> fewest;
    for (const ExportMaterial& m : materials.materials) {
        if (!m.asset.empty()) continue;
        const auto found = slotsOf.find(m.key);
        fewest.emplace_back(found == slotsOf.end() ? 0 : found->second, shownName(m));
    }
    std::sort(fewest.begin(), fewest.end());
    std::vector<std::string> names;
    for (const auto& entry : fewest) names.push_back(entry.second);
    std::string fix = "Give parts that look alike the same material";
    fix += names.empty() ? std::string(".") : ", starting with the ones on the fewest surfaces: " + listed(names) + ".";
    fix += " Later, a trim sheet could put many small parts on one material.";
    out.push_back(finding("material_count", overSeverity(measure.materials, target.materials),
                          "The building uses " + std::to_string(measure.materials) + " materials; the target allows " +
                              std::to_string(target.materials) + ".",
                          std::move(fix)));
}

// More mesh slots, about one draw call each, than the target's guide.
void addDrawCalls(std::vector<ScoreFinding>& out, const ExportReport& report, const QualityTarget& target)
{
    const ExportBudgetReport& measure = report.budget;
    long long calls = measure.slotCount;
    if (calls == 0) {
        for (const ExportFileOutput& file : report.fileOutputs) calls += file.slotCount;
    }
    const long long guide = static_cast<long long>(target.materials) * kDrawCallsPerMaterial;
    if (calls <= guide) return;
    std::string message = "The meshes have " + std::to_string(calls) +
                          " material slots, about one draw call each; the guide for this target is " +
                          std::to_string(guide) + ".";
    if (measure.maxMeshSlots > 0 && !measure.maxSlotsMesh.empty())
        message += " " + measure.maxSlotsMesh + " has the most, " + std::to_string(measure.maxMeshSlots) + ".";
    out.push_back(finding("draw_calls", overSeverity(calls, guide), std::move(message),
                          "Give parts that look alike the same material so each mesh needs fewer slots. Later, a trim "
                          "sheet could put many small parts on one material."));
}

// The items with the most triangles over all their placements, heaviest first.
std::vector<std::string> heaviestItems(const ExportBudgetReport& measure, std::size_t count)
{
    std::vector<const ExportItemOutput*> items;
    for (const ExportItemOutput& item : measure.items) items.push_back(&item);
    auto drawn = [](const ExportItemOutput* item) { return item->triangles * std::max(1, item->placed); };
    std::stable_sort(items.begin(), items.end(),
                     [&drawn](const ExportItemOutput* a, const ExportItemOutput* b) { return drawn(a) > drawn(b); });
    std::vector<std::string> names;
    for (std::size_t i = 0; i < items.size() && i < count; ++i) names.push_back(items[i]->name);
    return names;
}

// More drawn triangles than the target allows.
void addTriangles(std::vector<ScoreFinding>& out, const ExportReport& report, const QualityTarget& target)
{
    const long long drawn = report.budget.drawnTriangles > 0 ? report.budget.drawnTriangles : report.triangles;
    if (drawn <= target.buildingTriangles) return;
    std::string fix = target.nanite
                          ? "Nanite keeps the close-up detail and draws far away detail with fewer triangles, so "
                            "nothing needs to change for an engine that uses it."
                          : "Distance versions (LODs) draw far away detail with fewer triangles and keep the close-up "
                            "mesh as it is.";
    const std::vector<std::string> heavy = heaviestItems(report.budget, 3);
    if (!heavy.empty()) fix += " The heaviest items are " + listed(heavy) + ".";
    out.push_back(finding("triangles", overSeverity(drawn, target.buildingTriangles),
                          "The export draws " + triangleWords(drawn) + " triangles; the target allows " +
                              triangleWords(target.buildingTriangles) + ".",
                          std::move(fix)));
}

// Items whose one placement has more triangles than the target allows.
void addHeavyItems(std::vector<ScoreFinding>& out, const ExportBudgetReport& measure, const QualityTarget& target)
{
    std::vector<std::string> names;
    long long most = 0;
    for (const ExportItemOutput& item : measure.items) {
        if (item.triangles <= target.itemTriangles) continue;
        names.push_back(item.name + " (" + triangleWords(item.triangles) + ")");
        most = std::max(most, item.triangles);
    }
    if (names.empty()) return;
    const std::string fix = target.nanite
                                ? "Keep them if the detail matters, since Nanite draws far away detail with fewer "
                                  "triangles; otherwise pick a lighter asset."
                                : "Distance versions draw them with fewer triangles from far away; pick a lighter "
                                  "asset only if the close-up detail is not needed.";
    out.push_back(finding("heavy_items", overSeverity(most, target.itemTriangles),
                          counted(static_cast<long long>(names.size()), "item has", "items have") +
                              " more than the target's " + triangleWords(target.itemTriangles) +
                              " triangles for one placement: " + listed(names) + ".",
                          fix));
}

// Surfaces that show the neutral look, with no textures at all.
void addNeutralMaterials(std::vector<ScoreFinding>& out, const ExportMaterialSet& materials)
{
    std::vector<std::string> names;
    for (const ExportMaterial& m : materials.materials) {
        if (m.surface.empty() || !m.asset.empty() || needsNoMaps(m) || hasTextures(m)) continue;
        names.push_back(shownName(m));
    }
    if (names.empty()) return;
    out.push_back(finding("neutral_materials", "warning",
                          counted(static_cast<long long>(names.size()), "surface shows", "surfaces show") +
                              " the neutral look and " + (names.size() == 1 ? "has" : "have") + " no textures: " +
                              listed(names) + ".",
                          "Pick a library material for them in the Materials panel or with 'plynth material set'."));
}

// True for a material made of flat values only: every texture it names is a constant picture of at most
// kConstantMapSize pixels, as an import writes for a value of the source, or it names none. A game material shows
// such a material from its values, so no map is missing. A texture the export did not measure is not constant.
bool flatMaterial(const ExportMaterial& m, const std::map<std::string, const ExportTextureOutput*>& textures)
{
    std::vector<std::string> named(m.textures.begin(), m.textures.end());
    named.push_back(m.ormTexture);
    for (const std::string& texture : named) {
        if (texture.empty()) continue;
        const auto found = textures.find(fileName(texture));
        if (found == textures.end()) return false;
        if (found->second->width > kConstantMapSize || found->second->height > kConstantMapSize) return false;
    }
    return true;
}

// Materials without the base colour, normal or roughness map a game material needs. A material of flat values
// (flatMaterial), such as the colour only sample furniture, needs none (issue 189).
void addMissingMaps(std::vector<ScoreFinding>& out, const ExportMaterialSet& materials,
                    const std::map<std::string, const ExportTextureOutput*>& textures)
{
    std::vector<std::string> names;
    for (const ExportMaterial& m : materials.materials) {
        if (!m.surface.empty() || needsNoMaps(m) || flatMaterial(m, textures)) continue;
        std::vector<std::string> missing;
        if (m.textures[kBaseColour].empty()) missing.emplace_back("base colour");
        if (m.textures[kNormal].empty()) missing.emplace_back("normal");
        if (m.textures[kRoughness].empty() && m.ormTexture.empty()) missing.emplace_back("roughness");
        if (missing.empty()) continue;
        std::string phrase = shownName(m) + " (";
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i > 0) phrase += ", ";
            phrase += missing[i];
        }
        names.push_back(phrase + ")");
    }
    if (names.empty()) return;
    out.push_back(finding("missing_pbr_maps", "warning",
                          counted(static_cast<long long>(names.size()), "material misses", "materials miss") +
                              " a map a game material needs: " + listed(names) + ".",
                          "Add the missing maps to the material in the library; until then the engine uses flat "
                          "values."));
}

// Albedo limits in sRGB (0 to 255) from physically based material guides: real non-metals sit between these, real
// metals are bright. A metallic value is near 0 or near 1; the band between is a blend a real material seldom has.
constexpr double kNonMetalAlbedoMin = 30.0;
constexpr double kNonMetalAlbedoMax = 240.0;
constexpr double kMetalAlbedoMin = 180.0;
constexpr double kMetallicLow = 0.1;
constexpr double kMetallicHigh = 0.9;
constexpr double kRoughnessMin = 0.02;

// A linear colour value as sRGB from 0 to 255, clamped.
double srgbOf(double linear)
{
    const double c = std::clamp(linear, 0.0, 1.0);
    const double encoded = c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
    return encoded * 255.0;
}

// Plain values that no real material has: an albedo too dark or too bright for its kind, a metallic value between
// metal and non-metal, a roughness of zero. Only the values the material really uses are read: a channel with a
// texture is skipped, because the export does not measure the average of a picture.
void addMaterialValues(std::vector<ScoreFinding>& out, const ExportMaterialSet& materials)
{
    std::vector<std::string> albedo;
    std::vector<std::string> metallic;
    std::vector<std::string> roughness;
    for (const ExportMaterial& m : materials.materials) {
        if (needsNoMaps(m)) continue;
        const bool hasOrm = !m.ormTexture.empty();
        const double metal = m.metallic * m.settings.metallicScale;
        const bool metalFromValue = m.textures[kMetallic].empty() && !hasOrm;
        if (metalFromValue && metal > kMetallicLow && metal < kMetallicHigh)
            metallic.push_back(shownName(m) + " (" + oneDecimal(std::round(metal * 100.0) / 100.0) + ")");
        if (m.textures[kBaseColour].empty() && (!metalFromValue || metal <= kMetallicLow || metal >= kMetallicHigh)) {
            double sum = 0.0;
            for (std::size_t i = 0; i < 3; ++i) sum += srgbOf(m.baseColour[i] * m.settings.tint[i]);
            const double level = sum / 3.0;
            const bool isMetal = metalFromValue && metal >= kMetallicHigh;
            const bool bad = isMetal ? level < kMetalAlbedoMin : (level < kNonMetalAlbedoMin || level > kNonMetalAlbedoMax);
            if (bad) albedo.push_back(shownName(m) + " (" + std::to_string(static_cast<int>(std::lround(level))) + ")");
        }
        const double rough = m.roughness * m.settings.roughnessScale;
        if (m.textures[kRoughness].empty() && !hasOrm && rough < kRoughnessMin)
            roughness.push_back(shownName(m));
    }
    if (!albedo.empty())
        out.push_back(finding("material_albedo", "warning",
                              counted(static_cast<long long>(albedo.size()), "material has", "materials have") +
                                  " a base colour no real surface has, as a level from 0 to 255: " + listed(albedo) +
                                  ". Plain values were checked; the average of a texture was not.",
                              "Set the base colour between " + std::to_string(static_cast<int>(kNonMetalAlbedoMin)) +
                                  " and " + std::to_string(static_cast<int>(kNonMetalAlbedoMax)) +
                                  " for a non-metal, and at least " + std::to_string(static_cast<int>(kMetalAlbedoMin)) +
                                  " for a metal. Pure black and pure white do not exist in nature."));
    if (!metallic.empty())
        out.push_back(finding("material_metallic", "warning",
                              counted(static_cast<long long>(metallic.size()), "material has", "materials have") +
                                  " a metallic value between metal and non-metal: " + listed(metallic) + ".",
                              "Set metallic to 0 for a non-metal or to 1 for a metal. Use a map for rust or paint "
                              "on metal."));
    if (!roughness.empty())
        out.push_back(finding("material_roughness", "warning",
                              counted(static_cast<long long>(roughness.size()), "material has", "materials have") +
                                  " a roughness of 0, a perfect mirror: " + listed(roughness) + ".",
                              "Set roughness above 0.02. Even polished surfaces are slightly rough."));
}

// Meshes that got no lightmap UV map, so an engine cannot bake light on them.
void addLightmaps(std::vector<ScoreFinding>& out, const ExportReport& report)
{
    long long meshes = 0;
    for (const ExportFileOutput& file : report.fileOutputs) meshes += static_cast<long long>(file.meshes.size());
    const std::string fix = "Export again; every export gives each mesh a lightmap UV map.";
    if (meshes > 0) {
        if (report.lightmapMeshes >= meshes) return;
        const long long without = meshes - report.lightmapMeshes;
        out.push_back(finding("missing_lightmap_uvs", "warning",
                              std::to_string(without) + " of " + counted(meshes, "mesh", "meshes") +
                                  " have no lightmap UV map, so an engine cannot bake light on them.",
                              fix));
        return;
    }
    if (report.objects > 0 && report.lightmapMeshes == 0)
        out.push_back(finding("missing_lightmap_uvs", "warning",
                              "The last export made no lightmap UV maps, so an engine cannot bake light on it.", fix));
}

// Textures larger than the target's cap. Never for a target without a cap.
void addOverCap(std::vector<ScoreFinding>& out, const ExportBudgetReport& measure, const QualityTarget& target)
{
    if (!target.textureSize) return;
    const int cap = *target.textureSize;
    std::vector<std::string> names;
    for (const ExportTextureOutput& t : measure.textures) {
        if (t.width <= cap && t.height <= cap) continue;
        names.push_back(t.file + " (" + sizeWords(t.width, t.height) + ")");
    }
    if (names.empty()) return;
    out.push_back(finding("texture_over_cap", "warning",
                          counted(static_cast<long long>(names.size()), "texture is", "textures are") +
                              " larger than the target's " + std::to_string(cap) + " cap: " + listed(names) + ".",
                          "Export with this target to write them at most " + std::to_string(cap) +
                              " wide (the library files keep their size), or pick a target without a cap to keep "
                              "them at full size."));
}

// Reads a member of an object, or null when it is not there.
const Json* member(const Json& object, const char* key)
{
    if (!object.is_object()) return nullptr;
    const auto found = object.find(key);
    return found == object.end() ? nullptr : &*found;
}

// A text member; null reads as empty. Throws the JSON pointer when it has the wrong type or a required one is missing.
std::string readText(const Json& object, const char* key, const std::string& where, bool required = false)
{
    const Json* value = member(object, key);
    if (value == nullptr) {
        if (required) throw where + "/" + key;
        return {};
    }
    if (value->is_null()) return {};
    if (!value->is_string()) throw where + "/" + key;
    return value->get<std::string>();
}

// A number member, or fallback when it is not there.
double readNumber(const Json& object, const char* key, const std::string& where, double fallback)
{
    const Json* value = member(object, key);
    if (value == nullptr) return fallback;
    if (!value->is_number()) throw where + "/" + key;
    return value->get<double>();
}

// A true or false member, or false when it is not there.
bool readFlag(const Json& object, const char* key, const std::string& where)
{
    const Json* value = member(object, key);
    if (value == nullptr) return false;
    if (!value->is_boolean()) throw where + "/" + key;
    return value->get<bool>();
}

// A member of N numbers, or fallback when it is not there.
template <std::size_t N>
std::array<double, N> readNumbers(const Json& object, const char* key, const std::string& where,
                                  const std::array<double, N>& fallback)
{
    const Json* value = member(object, key);
    if (value == nullptr) return fallback;
    if (!value->is_array() || value->size() != N) throw where + "/" + key;
    std::array<double, N> out{};
    for (std::size_t i = 0; i < N; ++i) {
        if (!(*value)[i].is_number()) throw where + "/" + key;
        out[i] = (*value)[i].get<double>();
    }
    return out;
}

// The settings of one material in the materials file.
MaterialSettings readSettings(const Json& json, const std::string& where)
{
    MaterialSettings s;
    if (!json.is_object()) throw where;
    const std::string mapping = readText(json, "mapping", where);
    if (!mapping.empty()) {
        const std::optional<MaterialMapping> found = materialMappingFromName(mapping);
        if (!found) throw where + "/mapping";
        s.mapping = *found;
    }
    s.tiling = readNumbers<2>(json, "tiling", where, s.tiling);
    s.offset = readNumbers<2>(json, "offset", where, s.offset);
    s.rotation = readNumber(json, "rotation", where, s.rotation);
    s.worldTileSize = readNumbers<2>(json, "world_tile_size", where, s.worldTileSize);
    s.tint = readNumbers<3>(json, "tint", where, s.tint);
    s.roughnessScale = readNumber(json, "roughness_scale", where, s.roughnessScale);
    s.metallicScale = readNumber(json, "metallic_scale", where, s.metallicScale);
    s.normalStrength = readNumber(json, "normal_strength", where, s.normalStrength);
    s.occlusionStrength = readNumber(json, "occlusion_strength", where, s.occlusionStrength);
    if (const Json* emissive = member(json, "emissive"); emissive != nullptr && !emissive->is_null()) {
        if (!emissive->is_object()) throw where + "/emissive";
        s.emissiveColour = readNumbers<3>(*emissive, "colour", where + "/emissive", std::array<double, 3>{0.0, 0.0, 0.0});
        s.emissiveStrength = readNumber(*emissive, "strength", where + "/emissive", 0.0);
        if (const Json* follows = member(*emissive, "follows_lights"); follows != nullptr && follows->is_boolean()) {
            s.emissiveFollowsLights = follows->get<bool>();
        }
    }
    return s;
}

// One material entry of the materials file.
ExportMaterial readMaterial(const Json& entry, const std::string& where)
{
    if (!entry.is_object()) throw where;
    ExportMaterial m;
    m.key = readText(entry, "key", where, true);
    m.material = readText(entry, "material", where);
    m.asset = readText(entry, "asset", where);
    m.surface = readText(entry, "surface", where);
    m.name = readText(entry, "name", where);
    const std::string kind = readText(entry, "class", where);
    if (!kind.empty()) m.materialClass = materialClassFromName(kind).value_or(MaterialClass::Other);
    const std::string blend = readText(entry, "blend", where);
    if (blend == "masked") m.blend = MaterialBlend::Masked;
    else if (blend == "translucent") m.blend = MaterialBlend::Translucent;
    else if (!blend.empty() && blend != "opaque") throw where + "/blend";
    m.twoSided = readFlag(entry, "two_sided", where);
    const Json* textures = member(entry, "textures");
    if (textures == nullptr || !textures->is_object()) throw where + "/textures";
    for (std::size_t c = 0; c < kChannelNames.size(); ++c)
        m.textures[c] = readText(*textures, kChannelNames[c], where + "/textures");
    m.ormTexture = readText(*textures, "orm", where + "/textures");
    if (const Json* values = member(entry, "values"); values != nullptr) {
        const std::string at = where + "/values";
        if (!values->is_object()) throw at;
        m.baseColour = readNumbers<3>(*values, "base_color", at, m.baseColour);
        m.roughness = readNumber(*values, "roughness", at, m.roughness);
        m.metallic = readNumber(*values, "metallic", at, m.metallic);
        m.opacity = readNumber(*values, "opacity", at, m.opacity);
    }
    if (const Json* settings = member(entry, "settings"); settings != nullptr) m.settings = readSettings(*settings, where + "/settings");
    return m;
}

}

QualityScore scoreExport(const ExportReport& report, const ExportMaterialSet& materials, const QualityTarget& target)
{
    QualityScore score;
    score.target = target.id;
    std::vector<ScoreFinding>& out = score.findings;
    const ExportBudgetReport& measure = report.budget;
    std::map<std::string, const ExportTextureOutput*> textures;
    for (const ExportTextureOutput& t : measure.textures) textures[t.file] = &t;

    if (report.exported) addTextureMemory(out, measure, target);
    addOtherTarget(out, measure, target);
    if (!report.exported) {
        out.push_back(finding("not_written", "info",
                              report.checkedOnly ? "The last export only ran the checks and wrote no files, so "
                                                   "textures and lightmap UVs were not measured."
                                                 : "The last export wrote no files, so textures and lightmap UVs were "
                                                   "not measured.",
                              "Export to measure them too."));
    }
    addPackOrm(out, materials, textures, target);
    if (report.exported) addDuplicateTextures(out, report);
    addShareMaterials(out, materials);
    addMaterialCount(out, measure, materials, target);
    addDrawCalls(out, report, target);
    addTriangles(out, report, target);
    addHeavyItems(out, measure, target);
    addNeutralMaterials(out, materials);
    addMissingMaps(out, materials, textures);
    addMaterialValues(out, materials);
    if (report.exported) {
        addLightmaps(out, report);
        addOverCap(out, measure, target);
    }

    std::stable_sort(out.begin(), out.end(), [](const ScoreFinding& a, const ScoreFinding& b) {
        return severityRank(a.severity) < severityRank(b.severity);
    });
    int lost = 0;
    for (const ScoreFinding& f : out) {
        if (f.severity == "error") lost += kScoreErrorCost;
        else if (f.severity == "warning") lost += kScoreWarningCost;
    }
    score.score = std::max(0, 100 - lost);
    return score;
}

Json qualityScoreToJson(const QualityScore& score)
{
    Json findings = Json::array();
    for (const ScoreFinding& f : score.findings) {
        Json entry = Json::object();
        entry["code"] = f.code;
        entry["severity"] = f.severity;
        entry["message"] = f.message;
        entry["fix"] = f.fix;
        findings.push_back(std::move(entry));
    }
    Json out = Json::object();
    out["score"] = score.score;
    out["target"] = score.target;
    out["findings"] = std::move(findings);
    return out;
}

std::string qualityScoreWords(int score)
{
    if (score >= 90) return "Ready for the target";
    if (score >= 70) return "Close to the target";
    return "Needs work";
}

ExportMaterialSet exportMaterialSetFromJson(const Json& json, Status& status)
{
    status = Status{};
    ExportMaterialSet set;
    try {
        if (!json.is_object()) throw std::string();
        const Json* materials = member(json, "materials");
        if (materials == nullptr || !materials->is_array()) throw std::string("/materials");
        for (std::size_t i = 0; i < materials->size(); ++i)
            set.materials.push_back(readMaterial((*materials)[i], "/materials/" + std::to_string(i)));
        if (const Json* slots = member(json, "slots"); slots != nullptr) {
            if (!slots->is_array()) throw std::string("/slots");
            for (std::size_t i = 0; i < slots->size(); ++i) {
                const std::string where = "/slots/" + std::to_string(i);
                const Json& entry = (*slots)[i];
                if (!entry.is_object()) throw where;
                ExportSlot slot;
                slot.slot = readText(entry, "slot", where, true);
                slot.material = readText(entry, "material", where, true);
                slot.base = readText(entry, "base", where);
                set.slotList.push_back(std::move(slot));
            }
        }
    } catch (const std::string& where) {
        status = fail(ErrorCode::BadFile, "The materials file of the export is not valid.", where);
        return {};
    }
    return set;
}

LastExportScore scoreLastExport(const fs::path& projectFolder, const ProjectSettings& settings, std::string_view targetId)
{
    LastExportScore out;
    const std::string id = targetId.empty() ? settings.qualityTarget : std::string(targetId);
    const QualityTarget* target = findQualityTarget(id);
    if (target == nullptr) {
        out.status = fail(ErrorCode::InvalidValue,
                          "There is no quality target \"" + id + "\". The targets are: " + qualityTargetIdList() + ".");
        return out;
    }
    out.targetName = target->name;
    out.score.target = target->id;

    const ExportReportRead read = readExportReport(projectFolder);
    if (read.status.code == ErrorCode::NotFound) {
        out.status = fail(ErrorCode::NotFound, std::string(kNoExport));
        return out;
    }
    if (!read.status.ok()) {
        out.status = read.status;
        return out;
    }
    const ExportReport& report = read.report;
    if (report.objects == 0 && report.triangles == 0 && report.budget.drawnTriangles == 0 && report.budget.materials == 0) {
        out.status = fail(ErrorCode::NotFound, std::string(kNoExport));
        return out;
    }
    out.exported = report.exported;
    out.exportTarget = report.budget.target;

    ExportMaterialSet materials;
    bool materialsRead = false;
    if (!report.materialsFile.empty()) {
        std::ifstream in(exportFolder(projectFolder) / report.materialsFile.filename(), std::ios::binary);
        if (in) {
            const Json json = Json::parse(in, nullptr, false);
            Status status;
            if (!json.is_discarded()) materials = exportMaterialSetFromJson(json, status);
            materialsRead = !json.is_discarded() && status.ok();
        }
    }
    out.score = scoreExport(report, materials, *target);
    if (!materialsRead && report.exported) {
        out.score.findings.push_back(finding("materials_unread", "info",
                                             "The materials file of the last export is missing or cannot be read, so "
                                             "the maps were not checked.",
                                             "Export again to write it."));
    }
    return out;
}

}
