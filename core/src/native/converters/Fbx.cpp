#include "../AssetHulls.h"
#include "../ConvertSupport.h"
#include "../GlbInternal.h"

#include "plynth/core/ProjectFiles.h"

#include <ufbx.h>

#include <array>
#include <fstream>
#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// A ufbx string as text.
std::string text(const ufbx_string& s)
{
    return std::string(s.data, s.length);
}

// Looks for a texture file by its name beside the model and in the folders under it.
fs::path findByName(const fs::path& root, const std::string& name)
{
    if (name.empty()) return {};
    std::string base = name;
    std::replace(base.begin(), base.end(), '\\', '/');
    const std::string lower = [&] {
        std::string s = pathToUtf8(pathFromUtf8(base).filename());
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string file = pathToUtf8(it->path().filename());
        std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (file == lower) return it->path();
    }
    return {};
}

// Reads an FBX file with ufbx: metres, Z up, front toward minus Y.
class FbxConverter : public AssetGlbConverter {
public:
    std::string_view id() const override { return "fbx"; }
    std::vector<std::string> extensions() const override { return {".fbx"}; }
    bool needsBlender() const override { return false; }

    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token) const override
    {
        AssetConvertOutcome out;
        ufbx_load_opts opts = {};
        opts.target_axes = ufbx_axes_right_handed_z_up;
        opts.target_unit_meters = 1.0f;
        opts.generate_missing_normals = true;
        opts.ignore_missing_external_files = true;
        ufbx_error error;
        const std::string path = pathToUtf8(input.source);
        ufbx_scene* fbx = ufbx_load_file(path.c_str(), &opts, &error);
        if (!fbx) {
            out.status = fail(ErrorCode::BadFile, "The FBX file could not be read: " + text(error.description));
            return out;
        }
        NativeScene scene;
        scene.building = pathToUtf8(input.source.stem());
        const fs::path folder = input.source.parent_path();
        const fs::path images = input.outputFolder / "_images";

        std::map<const ufbx_texture*, fs::path> textureFiles;
        const auto fileOf = [&](const ufbx_texture* tex) -> fs::path {
            if (!tex) return {};
            if (const auto found = textureFiles.find(tex); found != textureFiles.end()) return found->second;
            fs::path result;
            std::error_code ec;
            const std::string absolute = text(tex->absolute_filename);
            if (!absolute.empty() && fs::is_regular_file(pathFromUtf8(absolute), ec)) {
                result = pathFromUtf8(absolute);
            } else if (tex->content.size > 0) {
                fs::create_directories(images, ec);
                std::string name = pathToUtf8(pathFromUtf8(text(tex->filename)).filename());
                if (name.empty()) name = "embedded_" + std::to_string(textureFiles.size()) + ".png";
                result = images / pathFromUtf8(name);
                std::ofstream file(result, std::ios::binary);
                file.write(static_cast<const char*>(tex->content.data), static_cast<std::streamsize>(tex->content.size));
            } else {
                result = findByName(folder, !text(tex->filename).empty() ? text(tex->filename) : text(tex->relative_filename));
            }
            textureFiles[tex] = result;
            return result;
        };
        const auto textureOf = [&](const ufbx_material_map& map, const char* role, const char* space, NativeMaterial& mat) {
            const fs::path file = fileOf(map.texture);
            if (file.empty() || glbi::imageMime(file).empty()) return;
            LibraryTexture t;
            t.file = file;
            t.role = role;
            t.colourSpace = space;
            t.hash = convert::fileHash16(file);
            const glbi::ImageFacts facts = glbi::imageFactsOf(file);
            t.width = facts.width;
            t.height = facts.height;
            t.bits = facts.bits;
            mat.textures.push_back(std::move(t));
        };

        std::map<const ufbx_material*, std::string> slotOfMaterial;
        const auto slotFor = [&](const ufbx_material* material) -> std::string {
            if (!material) return "default";
            if (const auto found = slotOfMaterial.find(material); found != slotOfMaterial.end()) return found->second;
            std::string key = text(material->name);
            if (key.empty()) key = "material_" + std::to_string(slotOfMaterial.size());
            NativeMaterial mat;
            mat.key = key;
            mat.slot = key;
            const ufbx_material_pbr_maps& pbr = material->pbr;
            mat.baseColour = {static_cast<float>(pbr.base_color.value_vec4.x), static_cast<float>(pbr.base_color.value_vec4.y),
                              static_cast<float>(pbr.base_color.value_vec4.z), static_cast<float>(pbr.opacity.value_real)};
            mat.metallic = static_cast<float>(pbr.metalness.value_real);
            mat.roughness = pbr.roughness.has_value ? static_cast<float>(pbr.roughness.value_real) : 0.5f;
            mat.emission = {static_cast<float>(pbr.emission_color.value_vec3.x), static_cast<float>(pbr.emission_color.value_vec3.y),
                            static_cast<float>(pbr.emission_color.value_vec3.z)};
            mat.emissionStrength = pbr.emission_factor.has_value ? static_cast<float>(pbr.emission_factor.value_real) : 0.0f;
            if (mat.emission[0] + mat.emission[1] + mat.emission[2] <= 0.0f) mat.emissionStrength = 0.0f;
            if (pbr.opacity.value_real < 1.0) mat.alpha = NativeAlpha::Blend;
            mat.doubleSided = material->features.double_sided.enabled;
            textureOf(pbr.base_color, "base_color", "srgb", mat);
            textureOf(pbr.normal_map, "normal", "linear", mat);
            textureOf(pbr.roughness, "roughness", "linear", mat);
            textureOf(pbr.metalness, "metallic", "linear", mat);
            textureOf(pbr.ambient_occlusion, "occlusion", "linear", mat);
            textureOf(pbr.emission_color, "emission", "srgb", mat);
            textureOf(pbr.opacity, "opacity", "linear", mat);
            mat.hash = glbi::materialHashOf(mat);
            scene.materials.push_back(std::move(mat));
            slotOfMaterial[material] = key;
            return key;
        };

        std::map<std::string, int> used;
        bool anyDefault = false;
        for (std::size_t ni = 0; ni < fbx->nodes.count; ++ni) {
            const ufbx_node* node = fbx->nodes.data[ni];
            const ufbx_mesh* fm = node->mesh;
            if (!fm || fm->num_faces == 0) continue;
            const ufbx_matrix world = node->geometry_to_world;
            const ufbx_matrix normalMatrix = ufbx_matrix_for_normals(&world);
            const double det = world.cols[0].x * (world.cols[1].y * world.cols[2].z - world.cols[1].z * world.cols[2].y) -
                               world.cols[0].y * (world.cols[1].x * world.cols[2].z - world.cols[1].z * world.cols[2].x) +
                               world.cols[0].z * (world.cols[1].x * world.cols[2].y - world.cols[1].y * world.cols[2].x);
            const bool mirrored = det < 0.0;
            NativeMesh mesh;
            std::map<std::array<std::uint32_t, 3>, std::uint32_t> cache;
            std::vector<Float2> uv;
            std::map<std::string, std::vector<std::uint32_t>> bySlot;
            std::vector<std::string> slotOrder;
            std::vector<std::uint32_t> tri(fm->max_face_triangles * 3);
            for (std::size_t f = 0; f < fm->num_faces; ++f) {
                const ufbx_face face = fm->faces.data[f];
                const std::uint32_t triangles = ufbx_triangulate_face(tri.data(), tri.size(), fm, face);
                const ufbx_material* material = nullptr;
                if (fm->face_material.count > f) {
                    const std::uint32_t slotIndex = fm->face_material.data[f];
                    if (slotIndex < fm->materials.count) material = fm->materials.data[slotIndex];
                }
                const std::string slot = slotFor(material);
                if (!material) anyDefault = true;
                if (bySlot.find(slot) == bySlot.end()) slotOrder.push_back(slot);
                for (std::uint32_t t = 0; t < triangles; ++t) {
                    for (std::uint32_t k = 0; k < 3; ++k) {
                        const std::uint32_t corner = tri[t * 3 + (mirrored ? 2 - k : k)];
                        const std::array<std::uint32_t, 3> key{fm->vertex_position.indices.data[corner],
                                                               fm->vertex_normal.exists ? fm->vertex_normal.indices.data[corner] : 0u,
                                                               fm->vertex_uv.exists ? fm->vertex_uv.indices.data[corner] : 0u};
                        auto found = cache.find(key);
                        if (found == cache.end()) {
                            const ufbx_vec3 p = ufbx_transform_position(&world, fm->vertex_position.values.data[key[0]]);
                            mesh.positions.push_back(Float3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
                            if (fm->vertex_normal.exists) {
                                ufbx_vec3 n = ufbx_transform_direction(&normalMatrix, fm->vertex_normal.values.data[key[1]]);
                                double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                                if (len == 0.0) len = 1.0;
                                mesh.normals.push_back(Float3{static_cast<float>(n.x / len), static_cast<float>(n.y / len), static_cast<float>(n.z / len)});
                            } else {
                                mesh.normals.push_back(Float3{});
                            }
                            if (fm->vertex_uv.exists) {
                                const ufbx_vec2 u = fm->vertex_uv.values.data[key[2]];
                                uv.push_back(Float2{static_cast<float>(u.x), static_cast<float>(u.y)});
                            } else {
                                uv.push_back(Float2{});
                            }
                            found = cache.emplace(key, static_cast<std::uint32_t>(mesh.positions.size() - 1)).first;
                        }
                        bySlot[slot].push_back(found->second);
                    }
                }
            }
            for (const std::string& slot : slotOrder) {
                NativeSubmesh sub;
                sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
                sub.indexCount = static_cast<std::uint32_t>(bySlot[slot].size());
                sub.slot = slot;
                mesh.indices.insert(mesh.indices.end(), bySlot[slot].begin(), bySlot[slot].end());
                mesh.submeshes.push_back(std::move(sub));
            }
            if (!fm->vertex_normal.exists) mesh.normals = convert::smoothNormals(mesh.positions, mesh.indices);
            if (fm->vertex_uv.exists) mesh.uvs.push_back(std::move(uv));
            std::string name = convert::partName(text(node->name));
            const int n = ++used[name];
            if (n > 1) name += "_" + std::to_string(n);
            mesh.name = name;
            if (!mesh.indices.empty()) convert::addPart(scene, std::move(mesh), name);
        }
        ufbx_free_scene(fbx);
        if (anyDefault) {
            NativeMaterial mat;
            mat.key = "default";
            mat.slot = "default";
            mat.baseColour = {0.8f, 0.8f, 0.8f, 1.0f};
            mat.hash = glbi::materialHashOf(mat);
            scene.materials.push_back(std::move(mat));
        }
        if (scene.instances.empty()) {
            out.status = fail(ErrorCode::BadFile, "The FBX file has no geometry.");
            return out;
        }
        convert::takeCollisionShapes(scene);
        convert::centreOnBottom(scene);
        out.status = convert::writeAssetScene(scene, input.outputFolder);
        std::error_code ec;
        fs::remove_all(images, ec);
        return out;
    }
};

const AssetGlbConverterRegistrar registrar(std::make_unique<FbxConverter>());

}

}
