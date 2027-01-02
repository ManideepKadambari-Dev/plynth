#include "plynth/core/native/NativeChecks.h"

#include "CheckShapes.h"
#include "ExportGroupOf.h"
#include "KeptWork.h"
#include "steps/InteriorFloors.h"

#include "plynth/core/catalog/MaterialClass.h"
#include "plynth/core/native/SceneMaterials.h"
#include "plynth/core/ProjectFiles.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <unordered_map>

namespace plynth {

namespace {

constexpr std::size_t kKeptIndices = 30000; // a smaller mesh is measured faster than its measures are looked up
constexpr double kEmptyUvArea = 1e-10;
constexpr double kMinFaceArea = 1e-8;
constexpr int kConstantSize = 4;
constexpr double kSliverRatio = 50.0;
constexpr double kSliverArea = 1e-4;
constexpr std::size_t kNamedObjects = 10; // the most objects one finding names

struct Collector {
    std::vector<QualityFinding> findings;
    long long total = 0;

    void add(std::string message, std::string object = {}, Id planId = {}) {
        ++total;
        if (static_cast<int>(findings.size()) < kMaxQualityFindings)
            findings.push_back({std::move(object), std::move(planId), std::move(message)});
    }
};

QualityCheckResult makeResult(std::string id, std::string name, QualityStatus status, std::string message, Collector* c = nullptr) {
    QualityCheckResult out;
    out.id = std::move(id);
    out.name = std::move(name);
    out.phase = QualityPhase::Scene;
    out.status = status;
    out.message = std::move(message);
    if (c) {
        out.findings = std::move(c->findings);
        if (c->total > kMaxQualityFindings)
            out.message += " " + std::to_string(c->total) + " findings in all, the first " + std::to_string(kMaxQualityFindings) + " are listed.";
    }
    return out;
}

std::string number(const char* pattern, double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, pattern, value);
    return buffer;
}

bool nameOk(const std::string& name) {
    if (name.empty())
        return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

bool startsWith(const std::string& text, const char* prefix) {
    return text.rfind(prefix, 0) == 0;
}

bool finiteMatrix(const NativeMatrix& m) {
    return std::all_of(m.begin(), m.end(), [](double v) { return std::isfinite(v); });
}

double determinant3(const NativeMatrix& m) {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

// The label of an instance in a finding: its object name, or the mesh's.
std::string label(const NativeScene& scene, const NativeInstance& instance) {
    if (!instance.object.empty())
        return instance.object;
    return instance.mesh < scene.meshes.size() ? scene.meshes[instance.mesh].name : std::string();
}

// Per submesh sums of one mesh, the UV set 0 being the material UVs.
struct SubStats {
    double area = 0.0;
    double uvArea = 0.0;
    long long empty = 0;
};

std::vector<SubStats> subStats(const NativeMesh& mesh, long long& slivers) {
    std::vector<NativeSubmesh> subs = mesh.submeshes;
    if (subs.empty())
        subs.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), std::string()});
    std::vector<SubStats> out(subs.size());
    const bool haveUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    slivers = 0;
    for (std::size_t s = 0; s < subs.size(); ++s) {
        const std::size_t end = std::min<std::size_t>(mesh.indices.size(), std::size_t(subs[s].firstIndex) + subs[s].indexCount);
        for (std::size_t i = subs[s].firstIndex; i + 2 < end; i += 3) {
            const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
            if (a >= mesh.positions.size() || b >= mesh.positions.size() || c >= mesh.positions.size())
                continue;
            const auto& pa = mesh.positions[a];
            const auto& pb = mesh.positions[b];
            const auto& pc = mesh.positions[c];
            const double e1[3] = {pb.x - pa.x, pb.y - pa.y, pb.z - pa.z};
            const double e2[3] = {pc.x - pa.x, pc.y - pa.y, pc.z - pa.z};
            const double e3[3] = {pc.x - pb.x, pc.y - pb.y, pc.z - pb.z};
            const double cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
            const double area = 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
            const double l1 = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
            const double l2 = std::sqrt(e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]);
            const double l3 = std::sqrt(e3[0] * e3[0] + e3[1] * e3[1] + e3[2] * e3[2]);
            const double longest = std::max({l1, l2, l3});
            if (longest > 0.0 && area < kSliverArea && longest > kSliverRatio * (2.0 * area / longest))
                ++slivers;
            out[s].area += area;
            if (haveUv) {
                const auto& uv = mesh.uvs[0];
                const double u1 = uv[b].x - uv[a].x, v1 = uv[b].y - uv[a].y, u2 = uv[c].x - uv[a].x, v2 = uv[c].y - uv[a].y;
                const double uvArea = 0.5 * std::abs(u1 * v2 - v1 * u2);
                out[s].uvArea += uvArea;
                if (uvArea < kEmptyUvArea && area > kMinFaceArea)
                    ++out[s].empty;
            }
        }
    }
    return out;
}

// The measures of a mesh as they are kept.
nlohmann::json measuresToJson(const std::vector<SubStats>& stats, long long slivers, char overlap) {
    nlohmann::json subs = nlohmann::json::array();
    for (const SubStats& s : stats)
        subs.push_back(nlohmann::json::array({s.area, s.uvArea, s.empty}));
    return nlohmann::json{{"subs", std::move(subs)}, {"slivers", slivers}, {"overlap", overlap != 0}};
}

// Takes the kept measures of a mesh. False when they are not whole.
bool takeMeasures(const nlohmann::json& kept, const NativeMesh& mesh, std::vector<SubStats>& stats, long long& slivers, char& overlap) {
    const auto subs = kept.find("subs");
    if (subs == kept.end() || !subs->is_array() || subs->size() != std::max<std::size_t>(1, mesh.submeshes.size()))
        return false;
    std::vector<SubStats> read;
    for (const auto& s : *subs) {
        if (!s.is_array() || s.size() != 3 || !s[0].is_number() || !s[1].is_number() || !s[2].is_number_integer())
            return false;
        read.push_back({s[0].get<double>(), s[1].get<double>(), s[2].get<long long>()});
    }
    if (!kept.contains("slivers") || !kept["slivers"].is_number_integer() || !kept.contains("overlap") || !kept["overlap"].is_boolean())
        return false;
    stats = std::move(read);
    slivers = kept["slivers"].get<long long>();
    overlap = kept["overlap"].get<bool>() ? 1 : 0;
    return true;
}

// The material key of a submesh of an instance: the one it names, whether or not the scene has it, else what the slot shows.
std::string materialKey(const NativeScene& scene, const NativeInstance& instance, std::size_t index, const std::string& slot,
                        const SceneMaterials& shown) {
    if (index < instance.materials.size() && !instance.materials[index].empty())
        return instance.materials[index];
    const std::size_t found = shown.ofSlot(slot);
    return found != SceneMaterials::kNone ? scene.materials[found].key : std::string();
}

// A piece of the modular kit that stands where a wall did (its id starts with its kind), so the scale check measures the
// walls whether the shell holds them or the kit does.
bool isWallKitPiece(const NativeInstance& instance) {
    if (instance.kind != "kit")
        return false;
    for (const char* prefix : {"Wall_", "Corner_", "Opening_", "Curved_", "Sloped_"}) {
        if (instance.id.rfind(prefix, 0) == 0)
            return true;
    }
    return false;
}

// The first names of a list for a sentence, and how many more there are.
std::string listed(const std::set<std::string>& names) {
    std::string out;
    std::size_t count = 0;
    for (const std::string& name : names) {
        if (count == kNamedObjects) {
            out += " and " + std::to_string(names.size() - count) + " more";
            break;
        }
        out += (count++ == 0 ? "" : ", ") + name;
    }
    return out;
}

// Says whether a material is the neutral look of a surface that waits for a material. A light strip or a bulb glows on
// purpose and waits for none.
bool isNeutralLook(const NativeMaterial& material) {
    return material.library.empty() && !material.surface.empty() && neutralSurfaceClass(material.surface) != MaterialClass::Light;
}

bool needsCollision(const std::string& kind) {
    static const std::set<std::string> kinds = {"walls", "floor", "slab", "stair", "roof", "item", "kit", "generator", "railing", "guard"};
    return kinds.count(kind) != 0;
}

}

std::vector<QualityCheckResult> runNativeQualityChecks(const NativeScene& scene, const NativeCheckParams& params) {
    std::vector<QualityCheckResult> results;
    const SceneMaterials shown(scene);
    std::unordered_map<std::string, const NativeMaterial*> materialByKey;
    for (const auto& material : scene.materials) {
        materialByKey.emplace(material.key, &material);
    }

    std::vector<std::vector<SubStats>> stats(scene.meshes.size());
    std::vector<long long> slivers(scene.meshes.size(), 0);
    // Whether the UVs of a piece of furniture overlap. Building surfaces tile on purpose, so they are not looked at.
    std::vector<char> overlaps(scene.meshes.size(), 0);
    {
        std::vector<const NativeInstance*> firstOf;
        std::vector<char> counted(scene.meshes.size(), 0);
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || counted[instance.mesh])
                continue;
            counted[instance.mesh] = 1;
            firstOf.push_back(&instance);
        }
        // Every triangle of the building is measured here, so the meshes are shared out over the cores.
        // A large mesh keeps its measures for as long as its content stays the same.
        keptwork::Records records(params.keptFile);
        tbb::parallel_for(std::size_t(0), firstOf.size(), [&](std::size_t i) {
            const std::size_t m = firstOf[i]->mesh;
            const NativeMesh& mesh = scene.meshes[m];
            const bool item = firstOf[i]->kind == "item";
            const bool keeps = !params.keptFile.empty() && !mesh.hash.empty() && mesh.indices.size() >= kKeptIndices;
            const std::string inputs = item ? "measures 1 item" : "measures 1";
            if (keeps) {
                const auto kept = records.find(mesh.hash, inputs);
                if (kept && takeMeasures(*kept, mesh, stats[m], slivers[m], overlaps[m]))
                    return;
            }
            stats[m] = subStats(mesh, slivers[m]);
            if (item && uvsOverlap(mesh))
                overlaps[m] = 1;
            if (keeps)
                records.put(mesh.hash, inputs, measuresToJson(stats[m], slivers[m], overlaps[m]));
        });
        records.save();
    }

    {
        Collector failures, warnings;
        long long total = 0;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size())
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            const long long count = static_cast<long long>(mesh.indices.size() / 3);
            if (count == 0) {
                failures.add(label(scene, instance) + " has no triangles.", label(scene, instance), instance.id);
                continue;
            }
            if (instance.kind != "kit")
                total += count;
            if (count > params.objectTriangles)
                warnings.add(label(scene, instance) + " has " + std::to_string(count) + " triangles, more than " +
                                 std::to_string(params.objectTriangles) + ".",
                             label(scene, instance), instance.id);
        }
        if (total > params.totalTriangles)
            warnings.add("The building has " + std::to_string(total) + " triangles, more than " + std::to_string(params.totalTriangles) + ".");
        Collector all;
        all.findings = failures.findings;
        all.findings.insert(all.findings.end(), warnings.findings.begin(), warnings.findings.end());
        if (all.findings.size() > static_cast<std::size_t>(kMaxQualityFindings))
            all.findings.resize(kMaxQualityFindings);
        all.total = failures.total + warnings.total;
        if (failures.total)
            results.push_back(makeResult("triangles", "Triangle counts", QualityStatus::Fail, "Some meshes are empty.", &all));
        else if (warnings.total)
            results.push_back(makeResult("triangles", "Triangle counts", QualityStatus::Warning, "Some meshes have many triangles.", &all));
        else
            results.push_back(makeResult("triangles", "Triangle counts", QualityStatus::Pass,
                                         "The building has " + std::to_string(total) + " triangles and no mesh is empty."));
    }

    {
        Collector c;
        std::map<std::string, std::string> seen;
        const bool unreal = params.profile == ExportProfile::Unreal;
        std::set<std::size_t> doneMeshes;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || !doneMeshes.insert(instance.mesh).second)
                continue;
            const std::string& name = scene.meshes[instance.mesh].name;
            if (unreal && !startsWith(name, "SM_"))
                c.add("Building mesh " + name + " does not start with SM_.", name, instance.id);
            if (!unreal)
                for (const char* prefix : {"SM_", "UCX_"})
                    if (startsWith(name, prefix))
                        c.add("Building mesh " + name + " starts with " + prefix +
                                  ", which game engines read as their own naming. Rename it.",
                              name, instance.id);
            if (!nameOk(name))
                c.add(name + " has a character other than letters, digits and underscore.", name, instance.id);
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            const auto found = seen.find(lower);
            if (found != seen.end())
                c.add("The name " + name + " is used twice (" + found->second + ").", name, instance.id);
            seen[lower] = name;
        }
        for (const auto& material : scene.materials)
            if (!nameOk(material.slot.empty() ? material.key : material.slot))
                c.add("The material slot name " + (material.slot.empty() ? material.key : material.slot) +
                          " has a character other than letters, digits and underscore.",
                      material.slot);
        if (c.total)
            results.push_back(makeResult("naming", "Naming", QualityStatus::Fail,
                                         unreal ? "Some names break the naming rules of unreal." : "Some names break the naming rules of plain.", &c));
        else
            results.push_back(makeResult("naming", "Naming", QualityStatus::Pass, "Every object, slot and texture name follows the naming rules."));
    }

    {
        Collector c;
        for (const auto& instance : scene.instances) {
            if (!finiteMatrix(instance.transform))
                c.add(label(scene, instance) + " has a transform that is not a number.", label(scene, instance), instance.id);
            else if (std::abs(determinant3(instance.transform)) < 1e-12)
                c.add(label(scene, instance) + " is scaled flat. Its transform cannot be undone.", label(scene, instance), instance.id);
        }
        if (c.total)
            results.push_back(makeResult("transforms", "Pivots and applied transforms", QualityStatus::Fail,
                                         "Some objects have a transform that cannot be used.", &c));
        else
            results.push_back(makeResult("transforms", "Pivots and applied transforms", QualityStatus::Pass,
                                         "Every object has a usable transform. Repeated items share one mesh in the file, placed by their transform."));
    }

    {
        Collector failures, warnings;
        std::set<std::size_t> done;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second)
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            if (mesh.indices.empty())
                continue;
            const std::string name = label(scene, instance);
            if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) {
                failures.add(name + " has no UV map.", name, instance.id);
                continue;
            }
            if (params.lightmapUvs && (mesh.uvs.size() < 2 || mesh.uvs[1].size() != mesh.positions.size()))
                failures.add(name + " has no lightmap UV map.", name, instance.id);
            long long empty = 0;
            for (const auto& sub : stats[instance.mesh])
                empty += sub.empty;
            if (empty)
                warnings.add(name + " has " + std::to_string(empty) + " face" + (empty == 1 ? "" : "s") + " whose UVs have no area.", name,
                             instance.id);
            if (overlaps[instance.mesh])
                warnings.add(name + " has UVs that overlap, so a baked map would share space.", name, instance.id);
        }
        Collector all;
        all.findings = failures.findings;
        all.findings.insert(all.findings.end(), warnings.findings.begin(), warnings.findings.end());
        if (all.findings.size() > static_cast<std::size_t>(kMaxQualityFindings))
            all.findings.resize(kMaxQualityFindings);
        all.total = failures.total + warnings.total;
        if (failures.total)
            results.push_back(makeResult("uvs", "UVs", QualityStatus::Fail,
                                         std::to_string(failures.total) + " mesh" + (failures.total == 1 ? " has" : "es have") + " no usable UVs.", &all));
        else if (warnings.total)
            results.push_back(makeResult("uvs", "UVs", QualityStatus::Warning, "Some UVs are empty or overlap.", &all));
        else
            results.push_back(makeResult("uvs", "UVs", QualityStatus::Pass, "Every mesh has usable UVs."));
    }

    {
        // pixels per metre of each material's base colour, over the faces that use it
        std::map<std::string, std::pair<double, double>> totals;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size())
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            for (std::size_t i = 0; i < mesh.submeshes.size() && i < stats[instance.mesh].size(); ++i) {
                const SubStats& sub = stats[instance.mesh][i];
                if (sub.uvArea <= 0.0 || sub.area <= 0.0)
                    continue;
                const std::string key = materialKey(scene, instance, i, mesh.submeshes[i].slot, shown);
                auto& total = totals[key];
                total.first += sub.uvArea;
                total.second += sub.area;
            }
        }
        std::map<std::string, double> densities;
        for (const auto& [key, total] : totals) {
            const auto it = materialByKey.find(key);
            if (it == materialByKey.end())
                continue;
            for (const auto& texture : it->second->textures) {
                if (texture.role != "base_color" || std::max(texture.width, texture.height) <= kConstantSize)
                    continue;
                densities[key] = std::sqrt(total.first * texture.width * texture.height / total.second);
                break;
            }
        }
        if (densities.empty()) {
            results.push_back(makeResult("texel_density", "Texture sharpness", QualityStatus::Pass,
                                         "No material has an image large enough to measure."));
        } else {
            std::vector<double> values;
            for (const auto& [key, value] : densities)
                values.push_back(value);
            std::sort(values.begin(), values.end());
            const double median = values.size() % 2 ? values[values.size() / 2] : 0.5 * (values[values.size() / 2 - 1] + values[values.size() / 2]);
            Collector c;
            bool far = false;
            for (const auto& [key, density] : densities) {
                const std::string text = key + " shows " + number("%.0f", density) + " pixels per metre, the median is " + number("%.0f", median) + ".";
                if (density < median * params.texelFailRatio) {
                    far = true;
                    c.add(text + " It is far blurrier than the rest. Give it a larger texture or scale its UVs up.", key);
                } else if (density < median * params.texelWarningRatio) {
                    c.add(text + " It is blurrier than the rest.", key);
                } else if (density < params.lowTexelDensity) {
                    c.add(text + " That is below " + number("%.0f", params.lowTexelDensity) + " pixels per metre.", key);
                }
            }
            if (far)
                results.push_back(makeResult("texel_density", "Texture sharpness", QualityStatus::Warning,
                                             "Some textures are much blurrier than the others.", &c));
            else if (c.total)
                results.push_back(makeResult("texel_density", "Texture sharpness", QualityStatus::Warning, "Some textures are blurry.", &c));
            else
                results.push_back(makeResult("texel_density", "Texture sharpness", QualityStatus::Pass,
                                             "The textures are about equally sharp (median " + number("%.0f", median) + " pixels per metre)."));
        }
    }

    {
        Collector c;
        std::set<std::size_t> done;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second || slivers[instance.mesh] == 0)
                continue;
            const std::string name = label(scene, instance);
            c.add(name + " has " + std::to_string(slivers[instance.mesh]) + " sliver triangle" + (slivers[instance.mesh] == 1 ? "" : "s") +
                      ", which can shade unevenly.",
                  name, instance.id);
        }
        if (c.total)
            results.push_back(makeResult("topology", "Clean topology", QualityStatus::Warning, "Some meshes have thin triangles.", &c));
        else
            results.push_back(makeResult("topology", "Clean topology", QualityStatus::Pass, "No mesh has sliver triangles."));
    }

    {
        Collector c;
        std::set<std::size_t> done;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second)
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            const std::string name = label(scene, instance);
            if (mesh.submeshes.empty() && !mesh.indices.empty()) {
                c.add(name + " has no materials.", name, instance.id);
                continue;
            }
            for (std::size_t i = 0; i < mesh.submeshes.size(); ++i)
                if (!materialByKey.count(materialKey(scene, instance, i, mesh.submeshes[i].slot, shown)))
                    c.add("The faces of " + name + " on slot " + mesh.submeshes[i].slot + " have no material.", name, instance.id);
        }
        std::set<std::string> reported;
        for (const auto& material : scene.materials)
            for (const auto& texture : material.textures) {
                if (texture.file.empty())
                    continue;
                std::error_code ec;
                if (!std::filesystem::exists(texture.file, ec) && reported.insert(pathToUtf8(texture.file)).second)
                    c.add("The texture file " + pathToUtf8(texture.file) + " of " + material.key + " is missing.", material.key);
            }
        // The slots that still show the neutral look are only a warning: the export is right, no material was chosen.
        std::map<std::string, std::set<std::string>> neutral;
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size())
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            for (std::size_t i = 0; i < mesh.submeshes.size(); ++i) {
                const std::string key = materialKey(scene, instance, i, mesh.submeshes[i].slot, shown);
                const auto material = materialByKey.find(key);
                if (material != materialByKey.end() && isNeutralLook(*material->second))
                    neutral[key].insert(label(scene, instance));
            }
        }
        const bool failed = c.total > 0;
        for (const auto& [key, users] : neutral) {
            const NativeMaterial& material = *materialByKey.at(key);
            const std::string& slot = material.slot.empty() ? material.key : material.slot;
            c.add("The slot " + slot + " has no material, so it shows the neutral " + material.surface + " look on " + listed(users) +
                      ". Pick a material for " + slot + ".",
                  slot);
        }
        if (failed)
            results.push_back(makeResult("materials", "Materials", QualityStatus::Fail, "Some materials or textures are missing.", &c));
        else if (c.total)
            results.push_back(makeResult("materials", "Materials", QualityStatus::Warning,
                                         "Some slots show the neutral look. Pick a material for them.", &c));
        else
            results.push_back(makeResult("materials", "Materials", QualityStatus::Pass, "Every face has a material and every texture file is there."));
    }

    {
        static const std::set<std::string> known = {"shell", "shell_inside", "shell_outside", "openings", "props", "exterior", "far"};
        Collector c, empty;
        if (params.groups) {
            // The files of a plain export, told by the rules the files were written by.
            std::vector<long long> taken(params.groups->size(), 0);
            for (const auto& instance : scene.instances) {
                if (instance.kind == "kit")
                    continue;
                const int group = exportGroupOf(*params.groups, instance);
                if (group < 0)
                    c.add(label(scene, instance) + " is in no group, so no file would hold it.", label(scene, instance), instance.id);
                else
                    ++taken[static_cast<std::size_t>(group)];
            }
            for (std::size_t g = 0; g < taken.size(); ++g)
                if (taken[g] == 0)
                    empty.add("The group " + (*params.groups)[g].id + " gets no object, so its file is not written.");
        } else {
            for (const auto& instance : scene.instances)
                if (!known.count(instance.group))
                    c.add(label(scene, instance) + " is in no group, so no file would hold it.", label(scene, instance), instance.id);
        }
        if (c.total)
            results.push_back(makeResult("groups", "Groups", QualityStatus::Fail, "Some objects belong to no group.", &c));
        else if (empty.total)
            results.push_back(makeResult("groups", "Groups", QualityStatus::Warning, "Some groups have no objects.", &empty));
        else
            results.push_back(makeResult("groups", "Groups", QualityStatus::Pass, "Every object is in a group and every group has objects."));
    }

    {
        Collector c;
        bool any = false;
        double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
        for (const auto& instance : scene.instances) {
            if ((instance.kind != "walls" && !isWallKitPiece(instance)) || instance.mesh >= scene.meshes.size())
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            for (int corner = 0; corner < 8; ++corner) {
                const double px = (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x;
                const double py = (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y;
                const double pz = (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z;
                const auto& m = instance.transform;
                const double w[3] = {m[0] * px + m[4] * py + m[8] * pz + m[12], m[1] * px + m[5] * py + m[9] * pz + m[13],
                                     m[2] * px + m[6] * py + m[10] * pz + m[14]};
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], w[a]);
                    hi[a] = std::max(hi[a], w[a]);
                }
                any = true;
            }
        }
        if (params.wallsMin && params.wallsMax) {
            if (!any) {
                if (!params.wallsLeftOut) c.add("No wall mesh was found to measure.");
            } else {
                const char* axes = "xyz";
                const std::array<double, 3>& roundedMin = params.wallsMinRounded ? *params.wallsMinRounded : *params.wallsMin;
                const std::array<double, 3>& roundedMax = params.wallsMaxRounded ? *params.wallsMaxRounded : *params.wallsMax;
                for (int a = 0; a < 3; ++a) {
                    if (lo[a] < (*params.wallsMin)[a] - params.boundsTolerance ||
                        (!params.wallsLeftOut && lo[a] > roundedMin[a] + params.boundsTolerance))
                        c.add(std::string("The lowest ") + axes[a] + " of the walls is " + number("%.4f", lo[a]) + " m, the plan says " +
                              number("%.4f", (*params.wallsMin)[a]) + " m.");
                    if (hi[a] > (*params.wallsMax)[a] + params.boundsTolerance ||
                        (!params.wallsLeftOut && hi[a] < roundedMax[a] - params.boundsTolerance))
                        c.add(std::string("The highest ") + axes[a] + " of the walls is " + number("%.4f", hi[a]) + " m, the plan says " +
                              number("%.4f", (*params.wallsMax)[a]) + " m.");
                }
            }
        }
        if (c.total)
            results.push_back(makeResult("scale", "Scale and units", QualityStatus::Fail, "The scale or units are wrong.", &c));
        else
            results.push_back(makeResult("scale", "Scale and units", QualityStatus::Pass, "The scene is metric at scale 1 and the walls match the plan."));
    }

    if (params.profile == ExportProfile::Unreal) {
        Collector c;
        std::set<std::size_t> done;
        // An asset of several parts can carry its collision on one of them, so an object counts as a whole.
        // The same goes for the faces of a shaft that were cut from a floor sent apart, which keeps their collision.
        std::set<std::pair<std::string, Id>> solid;
        for (const auto& instance : scene.instances) {
            if ((instance.library || !nativefloors::floorTagOf(instance).empty()) && instance.mesh < scene.meshes.size() && scene.meshes[instance.mesh].collision != AssemblyCollision::None)
                solid.insert({instance.kind, instance.id});
        }
        for (const auto& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second)
                continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            const std::string name = label(scene, instance);
            if (needsCollision(instance.kind) && mesh.collision == AssemblyCollision::None &&
                !((instance.library || instance.group == "shell_inside") && solid.count({instance.kind, instance.id}) != 0)) {
                c.add(name + " has no collision mesh.", name, instance.id);
                continue;
            }
            // A piece is the corner points the engine closes into a convex shape, so it only fails when they hold no
            // volume. A library asset's collision is made and checked with the asset.
            if (!instance.library && (mesh.collision == AssemblyCollision::Ucx || mesh.collision == AssemblyCollision::Convex))
                for (const auto& hull : mesh.hulls)
                    if (hullIsFlat(hull))
                        c.add(name + " has a collision piece that is not closed.", name, instance.id);
        }
        if (c.total)
            results.push_back(makeResult("collision", "Collision", QualityStatus::Fail, "Some collision is missing or not usable.", &c));
        else
            results.push_back(makeResult("collision", "Collision", QualityStatus::Pass,
                                         "Every wall, floor, slab, stair, roof, item, kit piece, railing and guard mesh has closed, convex collision."));
    }
    return results;
}

}
