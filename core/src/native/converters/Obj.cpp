#include "../AssetHulls.h"
#include "../ConvertSupport.h"
#include "../GlbInternal.h"

#include "plynth/core/ProjectFiles.h"

#include <tiny_obj_loader.h>

#include <array>
#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// A texture file named in a material, looked for beside the model. Empty when it is not there.
fs::path findTexture(const fs::path& folder, std::string name)
{
    if (name.empty()) return {};
    std::replace(name.begin(), name.end(), '\\', '/');
    std::error_code ec;
    fs::path file = (folder / pathFromUtf8(name)).lexically_normal();
    if (fs::is_regular_file(file, ec)) return file;
    file = folder / pathFromUtf8(name).filename();
    if (fs::is_regular_file(file, ec)) return file;
    return {};
}

LibraryTexture textureFor(const fs::path& file, const std::string& role, const std::string& space)
{
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.colourSpace = space;
    t.hash = convert::fileHash16(file);
    const glbi::ImageFacts facts = glbi::imageFactsOf(file);
    t.width = facts.width;
    t.height = facts.height;
    t.bits = facts.bits;
    return t;
}

// Reads a Wavefront OBJ with its MTL file. Y up, metres, as the OBJ importers of other tools take it.
class ObjConverter : public AssetGlbConverter {
public:
    std::string_view id() const override { return "obj"; }
    std::vector<std::string> extensions() const override { return {".obj"}; }
    bool needsBlender() const override { return false; }

    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token) const override
    {
        AssetConvertOutcome out;
        tinyobj::ObjReaderConfig config;
        config.triangulate = true;
        config.mtl_search_path = pathToUtf8(input.source.parent_path());
        tinyobj::ObjReader reader;
        if (!reader.ParseFromFile(pathToUtf8(input.source), config)) {
            out.status = fail(ErrorCode::BadFile, "The OBJ file could not be read: " + reader.Error());
            return out;
        }
        if (!reader.Warning().empty()) out.warnings.push_back(reader.Warning());
        const tinyobj::attrib_t& attrib = reader.GetAttrib();
        const auto& shapes = reader.GetShapes();
        const auto& mats = reader.GetMaterials();
        const fs::path folder = input.source.parent_path();

        NativeScene scene;
        scene.building = pathToUtf8(input.source.stem());
        std::vector<int> materialIndex(mats.size(), -1);
        const auto materialFor = [&](int id) -> std::string {
            if (id < 0 || static_cast<std::size_t>(id) >= mats.size()) return "default";
            const tinyobj::material_t& m = mats[static_cast<std::size_t>(id)];
            const std::string key = m.name.empty() ? "material_" + std::to_string(id) : m.name;
            if (materialIndex[static_cast<std::size_t>(id)] >= 0) return key;
            NativeMaterial mat;
            mat.key = key;
            mat.slot = key;
            mat.baseColour = {m.diffuse[0], m.diffuse[1], m.diffuse[2], m.dissolve};
            mat.metallic = m.metallic;
            mat.roughness = m.roughness > 0.0f ? m.roughness : 0.5f;
            mat.emission = {m.emission[0], m.emission[1], m.emission[2]};
            mat.emissionStrength = (m.emission[0] > 0 || m.emission[1] > 0 || m.emission[2] > 0) ? 1.0f : 0.0f;
            if (m.dissolve < 1.0f) mat.alpha = NativeAlpha::Blend;
            if (const fs::path f = findTexture(folder, m.diffuse_texname); !f.empty()) mat.textures.push_back(textureFor(f, "base_color", "srgb"));
            const std::string normal = !m.normal_texname.empty() ? m.normal_texname : m.bump_texname;
            if (const fs::path f = findTexture(folder, normal); !f.empty()) mat.textures.push_back(textureFor(f, "normal", "linear"));
            if (const fs::path f = findTexture(folder, m.roughness_texname); !f.empty()) mat.textures.push_back(textureFor(f, "roughness", "linear"));
            if (const fs::path f = findTexture(folder, m.metallic_texname); !f.empty()) mat.textures.push_back(textureFor(f, "metallic", "linear"));
            if (const fs::path f = findTexture(folder, m.emissive_texname); !f.empty()) mat.textures.push_back(textureFor(f, "emission", "srgb"));
            if (const fs::path f = findTexture(folder, m.alpha_texname); !f.empty()) mat.textures.push_back(textureFor(f, "opacity", "linear"));
            mat.hash = glbi::materialHashOf(mat);
            materialIndex[static_cast<std::size_t>(id)] = static_cast<int>(scene.materials.size());
            scene.materials.push_back(std::move(mat));
            return key;
        };

        std::map<std::string, int> used;
        for (const tinyobj::shape_t& shape : shapes) {
            const tinyobj::mesh_t& tm = shape.mesh;
            if (tm.indices.empty()) continue;
            NativeMesh mesh;
            std::map<std::array<int, 3>, std::uint32_t> cache;
            bool normals = true;
            std::vector<Float2> uv;
            std::map<std::string, std::vector<std::uint32_t>> bySlot;
            std::vector<std::string> slotOrder;
            for (std::size_t f = 0; f < tm.indices.size() / 3; ++f) {
                const std::string slot = materialFor(f < tm.material_ids.size() ? tm.material_ids[f] : -1);
                if (bySlot.find(slot) == bySlot.end()) slotOrder.push_back(slot);
                for (std::size_t k = 0; k < 3; ++k) {
                    const tinyobj::index_t& ix = tm.indices[f * 3 + k];
                    const std::array<int, 3> key{ix.vertex_index, ix.normal_index, ix.texcoord_index};
                    auto found = cache.find(key);
                    if (found == cache.end()) {
                        const std::size_t v = static_cast<std::size_t>(ix.vertex_index) * 3;
                        if (v + 2 >= attrib.vertices.size()) {
                            out.status = fail(ErrorCode::BadFile, "The OBJ file has a face that names a missing point.");
                            return out;
                        }
                        mesh.positions.push_back(Float3{attrib.vertices[v], -attrib.vertices[v + 2], attrib.vertices[v + 1]});
                        if (ix.normal_index >= 0 && static_cast<std::size_t>(ix.normal_index) * 3 + 2 < attrib.normals.size()) {
                            const std::size_t n = static_cast<std::size_t>(ix.normal_index) * 3;
                            mesh.normals.push_back(Float3{attrib.normals[n], -attrib.normals[n + 2], attrib.normals[n + 1]});
                        } else {
                            normals = false;
                            mesh.normals.push_back(Float3{});
                        }
                        if (ix.texcoord_index >= 0 && static_cast<std::size_t>(ix.texcoord_index) * 2 + 1 < attrib.texcoords.size()) {
                            const std::size_t t = static_cast<std::size_t>(ix.texcoord_index) * 2;
                            uv.push_back(Float2{attrib.texcoords[t], attrib.texcoords[t + 1]});
                        } else {
                            uv.push_back(Float2{});
                        }
                        found = cache.emplace(key, static_cast<std::uint32_t>(mesh.positions.size() - 1)).first;
                    }
                    bySlot[slot].push_back(found->second);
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
            if (!normals) mesh.normals = convert::smoothNormals(mesh.positions, mesh.indices);
            mesh.uvs.push_back(std::move(uv));
            std::string name = convert::partName(shape.name);
            const int n = ++used[name];
            if (n > 1) name += "_" + std::to_string(n);
            mesh.name = name;
            convert::addPart(scene, std::move(mesh), name);
        }
        for (const std::string& slot : std::vector<std::string>{"default"}) {
            bool needed = false;
            for (const NativeMesh& m : scene.meshes) {
                for (const NativeSubmesh& s : m.submeshes) needed = needed || s.slot == slot;
            }
            if (!needed) continue;
            NativeMaterial mat;
            mat.key = slot;
            mat.slot = slot;
            mat.baseColour = {0.8f, 0.8f, 0.8f, 1.0f};
            mat.roughness = 0.5f;
            mat.hash = glbi::materialHashOf(mat);
            scene.materials.push_back(std::move(mat));
        }
        if (scene.instances.empty()) {
            out.status = fail(ErrorCode::BadFile, "The OBJ file has no geometry.");
            return out;
        }
        convert::takeCollisionShapes(scene);
        convert::centreOnBottom(scene);
        out.status = convert::writeAssetScene(scene, input.outputFolder);
        return out;
    }
};

const AssetGlbConverterRegistrar registrar(std::make_unique<ObjConverter>());

}

}
