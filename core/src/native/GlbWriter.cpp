#include "plynth/core/native/GlbWriter.h"

#include "../FileIo.h"
#include "GlbInternal.h"

#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/SceneMaterials.h"

#include <nlohmann/json.hpp>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::ordered_json;

constexpr int kComponentFloat = 5126;
constexpr int kComponentUint = 5125;
constexpr int kTargetArray = 34962;
constexpr int kTargetElements = 34963;
constexpr std::uint64_t kMaxGlbBytes = 0xFFFFFFFFull;
constexpr std::size_t kOwnFileBytes = 64 * 1024; // a library mesh with less data than this stays in the GLB
constexpr std::string_view kMeshListName = "used.txt"; // the mesh files the GLB beside the folder names

// How the values of a list change on their way into the file.
enum class Turn {
    None,    // as they are
    Points,  // Float3 in Plynth axes to glTF axes
    Tangents, // Float4 in Plynth axes to glTF axes
    Unpainted, // Float4 colours with alpha 0
};

// The bytes one element of a list takes, in memory and in the file alike.
std::size_t elementBytes(Turn turn)
{
    return turn == Turn::None ? 1 : (turn == Turn::Points ? sizeof(Float3) : sizeof(Float4));
}

// Writes elements first to last of a list into the file's bytes.
void putTurned(Turn turn, const void* source, std::size_t first, std::size_t last, char* out)
{
    if (turn == Turn::None) {
        std::memcpy(out, static_cast<const char*>(source) + first, last - first);
        return;
    }
    if (turn == Turn::Points) {
        // (x, y, z) becomes (x, z, -y).
        const Float3* points = static_cast<const Float3*>(source);
        for (std::size_t i = first; i < last; ++i, out += sizeof(float) * 3) {
            const float turned[3] = {points[i].x, points[i].z, -points[i].y};
            std::memcpy(out, turned, sizeof turned);
        }
        return;
    }
    const Float4* values = static_cast<const Float4*>(source);
    for (std::size_t i = first; i < last; ++i, out += sizeof(float) * 4) {
        const Float4& v = values[i];
        const float tangent[4] = {v.x, v.z, -v.y, v.w};
        const float colour[4] = {v.x, v.y, v.z, 0.0f};
        std::memcpy(out, turn == Turn::Tangents ? tangent : colour, sizeof tangent);
    }
}

// A glTF document and its binary chunk, planned piece by piece. The lists stay where they are until the file's bytes are
// put together, so planning a file costs next to nothing and its bytes are only ever written once.
class Builder {
public:
    Json views = Json::array();
    Json accessors = Json::array();

    // Adds a list as one buffer view, aligned to 4. Gives the view index and where it starts in the binary chunk. The list
    // must live until fill ran, or come with an owner that keeps it.
    int addView(const void* data, std::size_t bytes, int target, std::uint64_t* offset = nullptr, Turn turn = Turn::None,
                std::shared_ptr<const void> owner = {})
    {
        Buffer& buffer = buffers_[current_];
        buffer.size = (buffer.size + 3) & ~std::uint64_t(3);
        const std::uint64_t at = buffer.size;
        if (bytes > 0) buffer.pieces.push_back(Piece{at, bytes, data, turn, std::move(owner)});
        buffer.size += bytes;
        Json view = Json::object();
        view["buffer"] = current_;
        view["byteOffset"] = at;
        view["byteLength"] = bytes;
        if (target != 0) view["target"] = target;
        views.push_back(std::move(view));
        if (offset) *offset = at;
        return static_cast<int>(views.size()) - 1;
    }

    // Lets the next views go into a new buffer, which is a file of its own, until closeBuffer.
    void openBuffer()
    {
        buffers_.emplace_back();
        current_ = buffers_.size() - 1;
    }

    void closeBuffer() { current_ = 0; }

    // How many buffers there are; the first is the binary chunk of the GLB.
    std::size_t buffers() const { return buffers_.size(); }

    // The size of a buffer, which ends on a multiple of 4.
    std::uint64_t size(std::size_t buffer = 0) const { return (buffers_[buffer].size + 3) & ~std::uint64_t(3); }

    // Writes a whole buffer, size() bytes, side by side.
    void fill(char* out, std::size_t buffer = 0) const
    {
        struct Part {
            const Piece* piece;
            std::size_t first;
            std::size_t last;
        };
        constexpr std::size_t atOnce = 4 * 1024 * 1024;
        std::vector<Part> parts;
        for (const Piece& piece : buffers_[buffer].pieces) {
            const std::size_t count = piece.bytes / elementBytes(piece.turn);
            const std::size_t step = atOnce / elementBytes(piece.turn);
            for (std::size_t first = 0; first < count; first += step) parts.push_back({&piece, first, std::min(count, first + step)});
            const std::uint64_t end = piece.at + piece.bytes;
            std::memset(out + end, 0, static_cast<std::size_t>(((end + 3) & ~std::uint64_t(3)) - end));
        }
        tbb::parallel_for(std::size_t(0), parts.size(), [&](std::size_t i) {
            const Part& part = parts[i];
            putTurned(part.piece->turn, part.piece->data, part.first, part.last, out + part.piece->at + part.first * elementBytes(part.piece->turn));
        });
    }

    // Adds an accessor over a view.
    int addAccessor(int view, std::uint64_t byteOffset, int componentType, std::size_t count, const char* type,
                    const Json& min = Json(), const Json& max = Json())
    {
        Json accessor = Json::object();
        accessor["bufferView"] = view;
        if (byteOffset != 0) accessor["byteOffset"] = byteOffset;
        accessor["componentType"] = componentType;
        accessor["count"] = count;
        accessor["type"] = type;
        if (!min.is_null()) accessor["min"] = min;
        if (!max.is_null()) accessor["max"] = max;
        accessors.push_back(std::move(accessor));
        return static_cast<int>(accessors.size()) - 1;
    }

private:
    struct Piece {
        std::uint64_t at;
        std::size_t bytes;
        const void* data;
        Turn turn;
        std::shared_ptr<const void> owner;
    };

    struct Buffer {
        std::vector<Piece> pieces;
        std::uint64_t size = 0;
    };

    std::vector<Buffer> buffers_{1};
    std::size_t current_ = 0;
};

// The data of a mesh in bytes, without its levels of detail.
std::size_t meshDataBytes(const NativeMesh& mesh)
{
    std::size_t bytes = (mesh.positions.size() + mesh.normals.size()) * sizeof(Float3) + mesh.indices.size() * sizeof(std::uint32_t) +
                        (mesh.tangents.size() + mesh.colours.size() + mesh.weathering.size()) * sizeof(Float4);
    for (const auto& set : mesh.uvs) bytes += set.size() * sizeof(Float2);
    for (const auto& hull : mesh.hulls) bytes += hull.size() * sizeof(Float3);
    return bytes;
}

// Adds a list of floats the builder keeps itself as one buffer view.
int addOwnedFloats(Builder& b, std::vector<float> list)
{
    const auto owner = std::make_shared<const std::vector<float>>(std::move(list));
    return b.addView(owner->data(), owner->size() * sizeof(float), 0, nullptr, Turn::None, owner);
}

// What is written for one mesh.
struct MeshWritten {
    int mesh = -1;                  // glTF mesh index
    std::vector<GlbStream> streams; // offsets inside the binary chunk
    std::vector<int> lodMeshes;     // glTF mesh indices of the lower levels, when written as meshes
};

// Adds one mesh: its streams, one primitive per submesh, and its Plynth extras. materialOf gives a glTF material
// index for a slot, or -1 for none. slotInPrimitive puts the slot name into each primitive's extras: the link's mesh
// files have no materials, and in the build file a face may show a material of another slot. lodMeshes also writes each lower level as a glTF mesh for MSFT_lod.
Status addMesh(Builder& b, Json& meshes, const NativeMesh& mesh, const std::function<int(const std::string&)>& materialOf, bool extras,
               bool slotInPrimitive, bool lods, bool lodMeshes, MeshWritten& written)
{
    const std::size_t count = mesh.positions.size();
    if (count == 0 || mesh.indices.empty()) return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has no triangles.");
    if (!mesh.normals.empty() && mesh.normals.size() != count) {
        return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has a different number of normals and points.");
    }
    if (!mesh.tangents.empty() && mesh.tangents.size() != count) {
        return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has a different number of tangents and points.");
    }
    for (const auto& set : mesh.uvs) {
        if (set.size() != count) return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has a UV set with a different number of points.");
    }
    if (mesh.uvs.size() > 8) return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has more than 8 UV sets.");
    if (mesh.indices.size() % 3 != 0) {
        return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has an index count that is not a multiple of 3.");
    }
    std::uint32_t top = 0;
    for (const std::uint32_t index : mesh.indices) top = std::max(top, index);
    if (top >= count) return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has an index past its points.");
    std::vector<NativeSubmesh> submeshes = mesh.submeshes;
    if (submeshes.empty()) submeshes.push_back(NativeSubmesh{0, static_cast<std::uint32_t>(mesh.indices.size()), {}});
    for (const NativeSubmesh& sub : submeshes) {
        if (static_cast<std::uint64_t>(sub.firstIndex) + sub.indexCount > mesh.indices.size()) {
            return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has a submesh past its indices.");
        }
    }

    written = MeshWritten{};
    const auto stream = [&](std::string name, std::uint64_t offset, std::uint64_t bytes, std::size_t elements, const char* type) {
        GlbStream s;
        s.name = std::move(name);
        s.offset = offset;
        s.length = bytes;
        s.count = static_cast<std::uint32_t>(elements);
        s.type = type;
        written.streams.push_back(std::move(s));
    };

    Json attributes = Json::object();
    {
        const Float3& start = mesh.positions.front();
        float lo[3] = {start.x, start.z, -start.y};
        float hi[3] = {start.x, start.z, -start.y};
        for (const Float3& p : mesh.positions) {
            const float turned[3] = {p.x, p.z, -p.y};
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], turned[k]);
                hi[k] = std::max(hi[k], turned[k]);
            }
        }
        std::uint64_t at = 0;
        const int view = b.addView(mesh.positions.data(), count * sizeof(Float3), kTargetArray, &at, Turn::Points);
        attributes["POSITION"] = b.addAccessor(view, 0, kComponentFloat, count, "VEC3", Json::array({lo[0], lo[1], lo[2]}),
                                               Json::array({hi[0], hi[1], hi[2]}));
        stream("position", at, count * sizeof(Float3), count, "f32x3");
    }
    if (mesh.normals.size() == count) {
        std::uint64_t at = 0;
        const int view = b.addView(mesh.normals.data(), count * sizeof(Float3), kTargetArray, &at, Turn::Points);
        attributes["NORMAL"] = b.addAccessor(view, 0, kComponentFloat, count, "VEC3");
        stream("normal", at, count * sizeof(Float3), count, "f32x3");
    }
    if (mesh.tangents.size() == count) {
        std::uint64_t at = 0;
        const int view = b.addView(mesh.tangents.data(), count * sizeof(Float4), kTargetArray, &at, Turn::Tangents);
        attributes["TANGENT"] = b.addAccessor(view, 0, kComponentFloat, count, "VEC4");
        stream("tangent", at, count * sizeof(Float4), count, "f32x4");
    }
    for (std::size_t set = 0; set < mesh.uvs.size(); ++set) {
        std::uint64_t at = 0;
        const int view = b.addView(mesh.uvs[set].data(), count * sizeof(Float2), kTargetArray, &at);
        attributes["TEXCOORD_" + std::to_string(set)] = b.addAccessor(view, 0, kComponentFloat, count, "VEC2");
        stream("uv" + std::to_string(set), at, count * sizeof(Float2), count, "f32x2");
    }
    // The colour layers. A mesh file of the link, the one written without materials, marks each point with alpha 0, since an
    // engine gives a mesh without colours plain white, alpha 1, which its material must not take for paint.
    const bool linkFile = !materialOf;
    const auto layer = [&](const std::vector<Float4>& colours, std::string_view attribute, std::string name) {
        std::uint64_t at = 0;
        const int view = b.addView(colours.data(), count * sizeof(Float4), kTargetArray, &at, linkFile ? Turn::Unpainted : Turn::None);
        attributes[std::string(attribute)] = b.addAccessor(view, 0, kComponentFloat, count, "VEC4");
        stream(std::move(name), at, count * sizeof(Float4), count, "f32x4");
    };
    const bool painted = mesh.weathering.size() == count;
    if (painted) layer(mesh.weathering, kGlbWeatheringAttribute, "colour");
    if (mesh.colours.size() == count) layer(mesh.colours, kGlbShapeAttribute, painted ? "shape" : "colour");
    std::uint64_t indexAt = 0;
    const int indexView = b.addView(mesh.indices.data(), mesh.indices.size() * 4, kTargetElements, &indexAt);
    stream("index", indexAt, mesh.indices.size() * 4, mesh.indices.size(), "u32");

    const auto primitives = [&](const std::vector<NativeSubmesh>& subs, int view, Json& out) {
        for (const NativeSubmesh& sub : subs) {
            Json prim = Json::object();
            prim["attributes"] = attributes;
            prim["indices"] = b.addAccessor(view, static_cast<std::uint64_t>(sub.firstIndex) * 4, kComponentUint, sub.indexCount, "SCALAR");
            const int material = materialOf ? materialOf(sub.slot) : -1;
            if (material >= 0) prim["material"] = material;
            prim["mode"] = 4;
            if (slotInPrimitive) prim["extras"] = Json{{"plynth_slot", sub.slot}};
            out.push_back(std::move(prim));
        }
    };

    Json prims = Json::array();
    primitives(submeshes, indexView, prims);

    Json meshExtras = Json::object();
    if (extras) {
        meshExtras["plynth_hash"] = mesh.hash;
        meshExtras["plynth_collision"] = std::string(assemblyCollisionName(mesh.collision));
        meshExtras["plynth_translucent"] = mesh.translucent;
    }
    Json hullAccessors = Json::array();
    for (std::size_t h = 0; h < mesh.hulls.size(); ++h) {
        const std::size_t bytes = mesh.hulls[h].size() * sizeof(Float3);
        if (bytes == 0) continue;
        std::uint64_t at = 0;
        const int view = b.addView(mesh.hulls[h].data(), bytes, kTargetArray, &at, Turn::Points);
        hullAccessors.push_back(b.addAccessor(view, 0, kComponentFloat, mesh.hulls[h].size(), "VEC3"));
        stream("hull_" + std::to_string(h), at, bytes, mesh.hulls[h].size(), "f32x3");
    }
    if (extras && !hullAccessors.empty()) meshExtras["plynth_hulls"] = hullAccessors;

    Json lodList = Json::array();
    if (lods) {
        for (std::size_t n = 0; n < mesh.lods.size() && n < 9; ++n) {
            const NativeLod& lod = mesh.lods[n];
            if (lod.indices.empty()) continue;
            for (const std::uint32_t index : lod.indices) {
                if (index >= count) {
                    return fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " has a level of detail index past its points.");
                }
            }
            std::uint64_t at = 0;
            const int view = b.addView(lod.indices.data(), lod.indices.size() * 4, kTargetElements, &at);
            stream("lod" + std::to_string(n + 1) + "_index", at, lod.indices.size() * 4, lod.indices.size(), "u32");
            const int whole = b.addAccessor(view, 0, kComponentUint, lod.indices.size(), "SCALAR");
            Json subs = Json::array();
            for (const NativeSubmesh& sub : lod.submeshes) subs.push_back(Json::array({sub.firstIndex, sub.indexCount, sub.slot}));
            lodList.push_back(Json{{"indices", whole}, {"submeshes", std::move(subs)}, {"error", lod.error}});
            if (lodMeshes) {
                Json lodPrims = Json::array();
                std::vector<NativeSubmesh> lodSubs = lod.submeshes;
                if (lodSubs.empty()) lodSubs.push_back(NativeSubmesh{0, static_cast<std::uint32_t>(lod.indices.size()), {}});
                primitives(lodSubs, view, lodPrims);
                Json lodMesh = Json::object();
                lodMesh["name"] = mesh.name + "_lod" + std::to_string(n + 1);
                lodMesh["primitives"] = std::move(lodPrims);
                lodMesh["extras"] = Json{{"plynth_lod_of", mesh.name}};
                meshes.push_back(std::move(lodMesh));
                written.lodMeshes.push_back(static_cast<int>(meshes.size()) - 1);
            }
        }
    }
    if (extras && !lodList.empty()) meshExtras["plynth_lods"] = lodList;

    Json out = Json::object();
    out["name"] = mesh.name;
    out["primitives"] = std::move(prims);
    if (!meshExtras.empty()) out["extras"] = std::move(meshExtras);
    meshes.push_back(std::move(out));
    written.mesh = static_cast<int>(meshes.size()) - 1;
    return {};
}

// A 4 by 4 as 16 numbers.
Json matrixJson(const NativeMatrix& m)
{
    Json out = Json::array();
    for (const double v : m) out.push_back(v);
    return out;
}

// The texture entries of a material in the file form of the library manifest (schema/asset-glb.schema.json).
Json texturesJson(const std::vector<LibraryTexture>& textures, const fs::path& folder)
{
    Json out = Json::array();
    for (const LibraryTexture& t : textures) {
        out.push_back(Json{{"hash", t.hash},
                           {"file", glbi::plainPathText(t.file, folder)},
                           {"role", t.role},
                           {"colour_space", t.colourSpace},
                           {"bits", t.bits},
                           {"width", t.width},
                           {"height", t.height}});
    }
    return out;
}

// What the instance carries, for its node's extras.
Json instanceExtras(const NativeInstance& inst)
{
    Json x = Json::object();
    if (!inst.object.empty()) x["plynth_object"] = inst.object;
    if (!inst.kind.empty()) x["plynth_kind"] = inst.kind;
    if (!inst.id.empty()) x["plynth_id"] = inst.id;
    if (!inst.floor.empty()) x["plynth_floor"] = inst.floor;
    if (!inst.group.empty()) x["plynth_group"] = inst.group;
    if (inst.interior) x["plynth_interior"] = true;
    if (!inst.materials.empty()) x["plynth_materials"] = inst.materials;
    if (!inst.customData.empty()) x["plynth_custom_data"] = inst.customData;
    if (!inst.tags.empty()) x["plynth_tags"] = inst.tags;
    if (inst.minDistance != 0.0 || inst.maxDistance != 0.0) x["plynth_distance"] = Json::array({inst.minDistance, inst.maxDistance});
    if (inst.opening) {
        x["plynth_opening"] = Json{{"id", inst.opening->opening},
                                   {"hinge", Json::array({inst.opening->hinge.x, inst.opening->hinge.y, inst.opening->hinge.z})},
                                   {"open_angle", inst.opening->openAngle},
                                   {"door", inst.opening->door}};
    }
    if (inst.library) x["plynth_library"] = Json{{"asset", inst.library->asset}, {"variant", inst.library->variant}, {"key", inst.library->key}};
    x["plynth_matrix"] = matrixJson(inst.transform);
    return x;
}

// The matrix of a node in glTF axes, as the floats a file holds.
Json nodeMatrix(const NativeMatrix& plynth)
{
    Json matrix = Json::array();
    for (const double v : glbi::matrixToGltf(plynth)) matrix.push_back(static_cast<double>(static_cast<float>(v)));
    return matrix;
}

// The size of a GLB with a JSON text, padded to a multiple of 4, and a binary chunk.
std::uint64_t glbSize(const std::string& json, const Builder& b)
{
    return 12 + 8 + json.size() + (b.size() == 0 ? 0 : 8 + b.size());
}

// Puts the 12 byte header and the chunks together into glbSize bytes.
void putGlb(const std::string& json, const Builder& b, char* out)
{
    const auto put32 = [&](std::uint32_t v) {
        std::memcpy(out, &v, 4);
        out += 4;
    };
    put32(0x46546C67);
    put32(2);
    put32(static_cast<std::uint32_t>(glbSize(json, b)));
    put32(static_cast<std::uint32_t>(json.size()));
    put32(0x4E4F534A);
    std::memcpy(out, json.data(), json.size());
    out += json.size();
    if (b.size() == 0) return;
    put32(static_cast<std::uint32_t>(b.size()));
    put32(0x004E4942);
    b.fill(out);
}

// Plans the whole GLB: its JSON text, padded to a multiple of 4, and its binary chunk. meshFiles gets the name of the file
// of each further buffer.
Status planGlb(const NativeScene& scene, const GlbWriteOptions& options, const fs::path& folder, Builder& b, std::string& json,
               std::vector<std::string>& meshFiles)
{
    Json meshes = Json::array();
    Json materials = Json::array();
    Json images = Json::array();
    Json textures = Json::array();
    std::set<std::string> extensions;

    // Images by file, so one picture is one image however many materials use it.
    std::map<std::string, int> textureOf;
    const auto textureFor = [&](const LibraryTexture& t) -> int {
        if (t.file.empty()) return -1;
        const std::string mime = glbi::imageMime(t.file);
        if (mime.empty()) return -1;
        const std::string key = pathToUtf8(t.file);
        if (const auto found = textureOf.find(key); found != textureOf.end()) return found->second;
        Json image = Json::object();
        image["name"] = pathToUtf8(t.file.filename());
        if (options.embedTextures) {
            std::ifstream in(t.file, std::ios::binary);
            if (!in) return -1;
            std::ostringstream text;
            text << in.rdbuf();
            const auto bytes = std::make_shared<const std::string>(text.str());
            image["bufferView"] = b.addView(bytes->data(), bytes->size(), 0, nullptr, Turn::None, bytes);
            image["mimeType"] = mime;
        } else {
            image["uri"] = glbi::relativeText(t.file, folder);
        }
        images.push_back(std::move(image));
        textures.push_back(Json{{"source", static_cast<int>(images.size()) - 1}});
        const int index = static_cast<int>(textures.size()) - 1;
        textureOf[key] = index;
        return index;
    };

    for (std::size_t i = 0; i < scene.materials.size(); ++i) {
        const NativeMaterial& m = scene.materials[i];
        Json pbr = Json::object();
        pbr["baseColorFactor"] = Json::array({m.baseColour[0], m.baseColour[1], m.baseColour[2], m.baseColour[3]});
        pbr["metallicFactor"] = m.metallic;
        pbr["roughnessFactor"] = m.roughness;
        Json mat = Json::object();
        mat["name"] = m.key;
        for (const LibraryTexture& t : m.textures) {
            const int index = textureFor(t);
            if (index < 0) continue;
            if (t.role == "base_color") {
                pbr["baseColorTexture"] = Json{{"index", index}};
            } else if (t.role == "normal") {
                mat["normalTexture"] = Json{{"index", index}};
            } else if (t.role == "orm") {
                pbr["metallicRoughnessTexture"] = Json{{"index", index}};
                mat["occlusionTexture"] = Json{{"index", index}};
            } else if (t.role == "metallic_roughness" && !pbr.contains("metallicRoughnessTexture")) {
                pbr["metallicRoughnessTexture"] = Json{{"index", index}};
            } else if (t.role == "occlusion" && !mat.contains("occlusionTexture")) {
                mat["occlusionTexture"] = Json{{"index", index}};
            } else if (t.role == "emission") {
                mat["emissiveTexture"] = Json{{"index", index}};
            }
        }
        mat["pbrMetallicRoughness"] = std::move(pbr);
        mat["alphaMode"] = m.alpha == NativeAlpha::Opaque ? "OPAQUE" : (m.alpha == NativeAlpha::Mask ? "MASK" : "BLEND");
        // glTF allows a cutoff only for a cut-out. Plynth's own files keep the number either way.
        if (options.extras || m.alpha == NativeAlpha::Mask) mat["alphaCutoff"] = m.alphaCutoff;
        mat["doubleSided"] = m.doubleSided;
        mat["emissiveFactor"] = Json::array({m.emission[0], m.emission[1], m.emission[2]});
        if (m.emissionStrength > 0.0f) {
            mat["extensions"] = Json{{"KHR_materials_emissive_strength", Json{{"emissiveStrength", m.emissionStrength}}}};
            extensions.insert("KHR_materials_emissive_strength");
        }
        if (options.extras) {
            Json x = Json::object();
            x["plynth_key"] = m.key;
            x["plynth_slot"] = m.slot;
            if (!m.library.empty()) x["plynth_library"] = m.library;
            if (!m.surface.empty()) x["plynth_surface"] = m.surface;
            x["plynth_tile_size"] = m.tileSize;
            x["plynth_hash"] = m.hash;
            x["plynth_emission"] = Json::array({m.emission[0], m.emission[1], m.emission[2]});
            x["plynth_emission_strength"] = m.emissionStrength;
            x["plynth_textures"] = texturesJson(m.textures, folder);
            mat["extras"] = std::move(x);
        }
        materials.push_back(std::move(mat));
    }
    const SceneMaterials shown(scene);
    std::map<std::string, int> madeMaterials; // the part slots, and the slots no material covers
    const auto materialFor = [&](std::size_t material, const std::string& slot) -> int {
        const bool partSlot = scene.partSlots.count(slot) != 0;
        if (material != SceneMaterials::kNone && !partSlot) return static_cast<int>(material);
        if (slot.empty()) return -1;
        if (const auto found = madeMaterials.find(slot); found != madeMaterials.end()) return found->second;
        // A part slot is a material of its own that looks like the shared one, so it can be changed alone.
        if (material != SceneMaterials::kNone) {
            Json copy = materials[material];
            copy["name"] = slot;
            if (copy.contains("extras")) {
                copy["extras"]["plynth_key"] = slot;
                copy["extras"]["plynth_slot"] = slot;
            }
            materials.push_back(std::move(copy));
            const int index = static_cast<int>(materials.size()) - 1;
            madeMaterials.emplace(slot, index);
            return index;
        }
        Json mat = Json::object();
        mat["name"] = slot;
        mat["pbrMetallicRoughness"] =
            Json{{"baseColorFactor", Json::array({0.8, 0.8, 0.8, 1.0})}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.5}};
        if (options.extras) mat["extras"] = Json{{"plynth_synthetic", true}, {"plynth_slot", slot}};
        materials.push_back(std::move(mat));
        const int index = static_cast<int>(materials.size()) - 1;
        madeMaterials.emplace(slot, index);
        return index;
    };

    std::vector<char> ownFile(scene.meshes.size(), 0);
    if (!options.meshFolder.empty()) {
        for (const NativeInstance& inst : scene.instances) {
            if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            ownFile[inst.mesh] = mesh.hash.size() == 40 && meshDataBytes(mesh) >= kOwnFileBytes ? 1 : 0;
        }
    }
    Json buffers = Json::array({Json::object()});
    std::vector<MeshWritten> written(scene.meshes.size());
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        const NativeMesh& mesh = scene.meshes[i];
        // A mesh is written with the materials its first placement shows.
        const std::function<int(const std::string&)> materialOf = [&](const std::string& slot) -> int {
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                if (mesh.submeshes[s].slot == slot) return materialFor(shown.ofMesh(i, s), slot);
            }
            return materialFor(shown.ofSlot(slot), slot);
        };
        if (ownFile[i]) b.openBuffer();
        if (const Status status = addMesh(b, meshes, scene.meshes[i], materialOf, options.extras, options.extras, options.lods, options.lods, written[i]);
            !status.ok()) {
            return status;
        }
        if (!ownFile[i]) continue;
        // The name stands for the data and for whether the levels of detail are in the file too.
        meshFiles.push_back(mesh.hash.substr(0, 20) + (options.lods ? "l.bin" : ".bin"));
        buffers.push_back(Json{{"uri", options.meshFolder + "/" + meshFiles.back()},
                               {"byteLength", b.size(b.buffers() - 1)},
                               {"extras", Json{{"plynth_mesh", written[i].mesh}}}});
        b.closeBuffer();
    }

    Json nodes = Json::array();
    Json roots = Json::array();
    const auto addRoot = [&](Json node) {
        nodes.push_back(std::move(node));
        roots.push_back(static_cast<int>(nodes.size()) - 1);
    };

    std::map<std::size_t, std::vector<std::size_t>> byMesh;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (scene.instances[i].mesh >= scene.meshes.size()) {
            return fail(ErrorCode::InvalidValue, "The instance " + scene.instances[i].object + " names a mesh that is not in the scene.");
        }
        byMesh[scene.instances[i].mesh].push_back(i);
    }
    std::set<std::size_t> instanced;
    if (options.gpuInstancing) {
        for (const auto& [mesh, list] : byMesh) {
            if (list.size() < 2) continue;
            instanced.insert(mesh);
            std::vector<float> t, r, s;
            Json perInstance = Json::array();
            for (const std::size_t i : list) {
                std::array<double, 3> tt{}, ss{};
                std::array<double, 4> qq{};
                glbi::decomposeMatrix(glbi::matrixToGltf(scene.instances[i].transform), tt, qq, ss);
                t.insert(t.end(), {static_cast<float>(tt[0]), static_cast<float>(tt[1]), static_cast<float>(tt[2])});
                r.insert(r.end(), {static_cast<float>(qq[0]), static_cast<float>(qq[1]), static_cast<float>(qq[2]), static_cast<float>(qq[3])});
                s.insert(s.end(), {static_cast<float>(ss[0]), static_cast<float>(ss[1]), static_cast<float>(ss[2])});
                perInstance.push_back(instanceExtras(scene.instances[i]));
            }
            Json attrs = Json::object();
            attrs["TRANSLATION"] = b.addAccessor(addOwnedFloats(b, std::move(t)), 0, kComponentFloat, list.size(), "VEC3");
            attrs["ROTATION"] = b.addAccessor(addOwnedFloats(b, std::move(r)), 0, kComponentFloat, list.size(), "VEC4");
            attrs["SCALE"] = b.addAccessor(addOwnedFloats(b, std::move(s)), 0, kComponentFloat, list.size(), "VEC3");
            Json node = Json::object();
            const std::string& first = scene.instances[list.front()].object;
            node["name"] = first.empty() ? scene.meshes[mesh].name : first;
            node["mesh"] = written[mesh].mesh;
            node["extensions"] = Json{{"EXT_mesh_gpu_instancing", Json{{"attributes", std::move(attrs)}}}};
            if (options.extras) node["extras"] = Json{{"plynth_instances", std::move(perInstance)}};
            extensions.insert("EXT_mesh_gpu_instancing");
            addRoot(std::move(node));
        }
    }
    // Without the extras, which name each placement's own materials, a placement that shows others than the mesh was written
    // with gets a mesh entry of its own. It names the same points and indices, so nothing is stored twice.
    std::map<std::pair<std::size_t, std::vector<int>>, MeshWritten> restyled;
    const auto meshFor = [&](const NativeInstance& inst) -> const MeshWritten& {
        const MeshWritten& first = written[inst.mesh];
        if (options.extras || inst.materials.empty()) return first;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        std::map<int, int> swapped;
        std::vector<int> key;
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const std::string& slot = mesh.submeshes[s].slot;
            const int was = materialFor(shown.ofMesh(inst.mesh, s), slot);
            const int now = materialFor(shown.ofInstance(inst, mesh, s), slot);
            key.push_back(now);
            if (was != now) swapped[static_cast<int>(s)] = now;
        }
        if (swapped.empty()) return first;
        const auto found = restyled.find({inst.mesh, key});
        if (found != restyled.end()) return found->second;
        const auto copyOf = [&](int index, const std::vector<NativeSubmesh>& subs) {
            Json copy = meshes[static_cast<std::size_t>(index)];
            for (std::size_t p = 0; p < copy["primitives"].size() && p < subs.size(); ++p) {
                for (const auto& [s, material] : swapped) {
                    if (mesh.submeshes[static_cast<std::size_t>(s)].slot == subs[p].slot) copy["primitives"][p]["material"] = material;
                }
            }
            meshes.push_back(std::move(copy));
            return static_cast<int>(meshes.size()) - 1;
        };
        MeshWritten made;
        made.mesh = copyOf(first.mesh, mesh.submeshes);
        std::size_t level = 0;
        for (const NativeLod& lod : mesh.lods) {
            if (lod.indices.empty()) continue;
            if (level >= first.lodMeshes.size()) break;
            made.lodMeshes.push_back(copyOf(first.lodMeshes[level++], lod.submeshes));
        }
        return restyled.emplace(std::pair{inst.mesh, std::move(key)}, std::move(made)).first->second;
    };
    for (const NativeInstance& inst : scene.instances) {
        if (instanced.count(inst.mesh) != 0) continue;
        const MeshWritten& meshShown = meshFor(inst);
        Json node = Json::object();
        node["name"] = inst.object.empty() ? scene.meshes[inst.mesh].name : inst.object;
        node["mesh"] = meshShown.mesh;
        if (inst.transform != kNativeIdentity) node["matrix"] = nodeMatrix(inst.transform);
        if (options.extras) node["extras"] = instanceExtras(inst);
        else if (inst.maxDistance > 0.0) node["extras"] = Json{{"plynth_cull_distance", inst.maxDistance}};
        const std::vector<int>& lodMeshes = meshShown.lodMeshes;
        if (!lodMeshes.empty()) {
            Json ids = Json::array();
            for (const int lodMesh : lodMeshes) {
                Json lodNode = Json::object();
                lodNode["name"] = node["name"].get<std::string>() + "_lod";
                lodNode["mesh"] = lodMesh;
                if (node.contains("matrix")) lodNode["matrix"] = node["matrix"];
                nodes.push_back(std::move(lodNode));
                ids.push_back(static_cast<int>(nodes.size()) - 1);
            }
            node["extensions"] = Json{{"MSFT_lod", Json{{"ids", std::move(ids)}}}};
            extensions.insert("MSFT_lod");
        }
        addRoot(std::move(node));
    }

    // Collision hulls as point clouds in nodes named UCX_<mesh>_<NN>, for an engine file. The hulls keep no faces.
    if (options.collision) {
        for (const NativeInstance& inst : scene.instances) {
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            for (std::size_t h = 0; h < mesh.hulls.size(); ++h) {
                if (mesh.hulls[h].empty()) continue;
                const int view = b.addView(mesh.hulls[h].data(), mesh.hulls[h].size() * sizeof(Float3), kTargetArray, nullptr, Turn::Points);
                Json prim = Json::object();
                prim["attributes"] = Json{{"POSITION", b.addAccessor(view, 0, kComponentFloat, mesh.hulls[h].size(), "VEC3")}};
                prim["mode"] = 0;
                char number[16];
                std::snprintf(number, sizeof number, "%02zu", h);
                meshes.push_back(Json{{"name", "UCX_" + mesh.name + "_" + number},
                                      {"primitives", Json::array({std::move(prim)})},
                                      {"extras", Json{{"plynth_hull_of", mesh.name}}}});
                Json node = Json::object();
                node["name"] = "UCX_" + (inst.object.empty() ? mesh.name : inst.object) + "_" + number;
                node["mesh"] = static_cast<int>(meshes.size()) - 1;
                if (inst.transform != kNativeIdentity) node["matrix"] = nodeMatrix(inst.transform);
                addRoot(std::move(node));
            }
        }
    }

    // The shared material of a part slot is not left behind when no face shows it any more.
    if (!scene.partSlots.empty() && !options.extras) {
        std::vector<char> used(materials.size(), 0);
        for (const Json& mesh : meshes) {
            for (const Json& prim : mesh["primitives"]) {
                if (prim.contains("material")) used[prim["material"].get<std::size_t>()] = 1;
            }
        }
        std::vector<int> moved(materials.size(), 0);
        Json kept = Json::array();
        for (std::size_t i = 0; i < used.size(); ++i) {
            moved[i] = static_cast<int>(kept.size());
            if (used[i]) kept.push_back(std::move(materials[i]));
        }
        materials = std::move(kept);
        for (Json& mesh : meshes) {
            for (Json& prim : mesh["primitives"]) {
                if (prim.contains("material")) prim["material"] = moved[prim["material"].get<std::size_t>()];
            }
        }
    }

    Json asset = Json{{"version", "2.0"}, {"generator", "Plynth"}};
    if (options.extras) {
        Json floors = Json::array();
        for (const NativeFloor& f : scene.floors) floors.push_back(Json{{"id", f.id}, {"name", f.name}, {"elevation", f.elevation}, {"top", f.top}});
        ExportAssembly holder;
        holder.building = scene.building;
        holder.components = scene.others;
        holder.glow = scene.glow;
        const Json assembly = exportAssemblyToJson(holder);
        Json plynth = Json::object();
        plynth["format"] = std::string(kPlynthGlbFormat);
        plynth["version"] = kPlynthGlbVersion;
        plynth["building"] = scene.building;
        plynth["floors"] = std::move(floors);
        plynth["others"] = assembly.contains("components") ? assembly["components"] : Json::array();
        plynth["glow"] = assembly.contains("glow") ? assembly["glow"] : Json::array();
        plynth["tags"] = scene.tags;
        if (scene.lighting) {
            Json lighting = Json::object();
            if (scene.lighting->sun) {
                const NativeSun& sun = *scene.lighting->sun;
                lighting["sun"] = Json{{"direction", sun.direction}, {"energy", sun.energy}, {"azimuth", sun.azimuth}, {"elevation", sun.elevation}};
            }
            if (scene.lighting->sky) {
                const NativeSky& sky = *scene.lighting->sky;
                lighting["sky"] = Json{{"strength", sky.strength}, {"top", sky.topColour}, {"horizon", sky.horizonColour}};
            }
            plynth["lighting"] = std::move(lighting);
        }
        asset["extras"] = Json{{"plynth", std::move(plynth)}};
    }

    Json doc = Json::object();
    doc["asset"] = std::move(asset);
    if (!extensions.empty()) {
        Json used = Json::array();
        for (const std::string& e : extensions) used.push_back(e);
        doc["extensionsUsed"] = std::move(used);
    }
    doc["scene"] = 0;
    doc["scenes"] = Json::array({Json{{"nodes", std::move(roots)}}});
    doc["nodes"] = std::move(nodes);
    if (!meshes.empty()) doc["meshes"] = std::move(meshes);
    if (!materials.empty()) doc["materials"] = std::move(materials);
    if (!textures.empty()) doc["textures"] = std::move(textures);
    if (!images.empty()) doc["images"] = std::move(images);
    // The first buffer is always the GLB's own, and glTF has no empty ones.
    static constexpr std::uint32_t nothing = 0;
    if (!meshFiles.empty() && b.size() == 0) b.addView(&nothing, sizeof nothing, 0);
    if (!b.accessors.empty()) doc["accessors"] = std::move(b.accessors);
    if (!b.views.empty()) doc["bufferViews"] = std::move(b.views);
    if (b.size() != 0) {
        buffers[0]["byteLength"] = b.size();
        doc["buffers"] = std::move(buffers);
    }

    json = doc.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (12 + 8 + json.size() + 8 + b.size() > kMaxGlbBytes) {
        return fail(ErrorCode::InvalidValue, "The scene is too big for one GLB file (4 GiB).");
    }
    while (json.size() % 4 != 0) json.push_back(' ');
    return {};
}

}

GlbBytes writeGlbToMemory(const NativeScene& scene, const GlbWriteOptions& options)
{
    GlbBytes result;
    Builder b;
    std::string json;
    std::vector<std::string> none;
    GlbWriteOptions whole = options;
    whole.meshFolder.clear();
    result.status = planGlb(scene, whole, {}, b, json, none);
    if (!result.status.ok()) return result;
    result.bytes.resize(static_cast<std::size_t>(glbSize(json, b)));
    putGlb(json, b, reinterpret_cast<char*>(result.bytes.data()));
    return result;
}

namespace {

// Writes the mesh files that are not there yet, side by side.
Status writeMeshFiles(const Builder& b, const std::vector<std::string>& names, const fs::path& folder)
{
    std::error_code ec;
    fs::create_directories(folder, ec);
    std::vector<char> bad(names.size(), 0);
    tbb::parallel_for(std::size_t(0), names.size(), [&](std::size_t i) {
        const fs::path file = folder / pathFromUtf8(names[i]);
        const std::size_t size = static_cast<std::size_t>(b.size(i + 1));
        std::error_code missing;
        if (fs::file_size(file, missing) == size && !missing) return;
        const std::unique_ptr<char[]> bytes = std::make_unique_for_overwrite<char[]>(size);
        b.fill(bytes.get(), i + 1);
        if (!fileio::writeAtomic(file, std::string_view(bytes.get(), size)).ok()) bad[i] = 1;
    });
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (bad[i]) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(folder / pathFromUtf8(names[i])) + " could not be written.");
    }
    return {};
}

// Removes the mesh files no longer needed. Those of the GLB before this one stay, since someone may still be reading it.
void tidyMeshFiles(const std::vector<std::string>& names, const fs::path& folder)
{
    std::set<std::string> keep(names.begin(), names.end());
    const fs::path list = folder / pathFromUtf8(kMeshListName);
    std::string now;
    for (const std::string& name : keep) now += name + "\n";
    {
        std::ifstream in(list, std::ios::binary);
        for (std::string line; std::getline(in, line);) keep.insert(line);
    }
    keep.insert(std::string(kMeshListName));
    if (!fileio::writeAtomic(list, now).ok()) return;
    std::error_code ec;
    std::vector<fs::path> gone;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!keep.contains(pathToUtf8(it->path().filename()))) gone.push_back(it->path());
    }
    for (const fs::path& file : gone) {
        std::error_code ignore;
        fs::remove(file, ignore);
    }
}

}

Status writeGlb(const NativeScene& scene, const fs::path& file, const GlbWriteOptions& options)
{
    Builder b;
    std::string json;
    std::vector<std::string> meshFiles;
    if (const Status status = planGlb(scene, options, file.parent_path(), b, json, meshFiles); !status.ok()) return status;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path meshFolder = file.parent_path() / pathFromUtf8(options.meshFolder);
    if (!meshFiles.empty()) {
        if (const Status status = writeMeshFiles(b, meshFiles, meshFolder); !status.ok()) return status;
    }
    // The memory is not cleared first, since every byte of it is written.
    const std::size_t size = static_cast<std::size_t>(glbSize(json, b));
    const std::unique_ptr<char[]> bytes = std::make_unique_for_overwrite<char[]>(size);
    putGlb(json, b, bytes.get());
    if (const Status written = fileio::writeAtomic(file, std::string_view(bytes.get(), size)); !written.ok()) {
        return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    }
    if (!options.meshFolder.empty() && fs::is_directory(meshFolder, ec)) tidyMeshFiles(meshFiles, meshFolder);
    return {};
}

namespace {

// Plans the file of one mesh: its streams, its JSON text and its binary chunk.
GlbMeshFile planMesh(const NativeMesh& mesh, Builder& b, std::string& json)
{
    GlbMeshFile result;
    Json meshes = Json::array();
    MeshWritten written;
    if (result.status = addMesh(b, meshes, mesh, nullptr, true, true, true, false, written); !result.status.ok()) return result;
    Json doc = Json::object();
    doc["asset"] = Json{{"version", "2.0"}, {"generator", "Plynth"}};
    doc["scene"] = 0;
    doc["scenes"] = Json::array({Json{{"nodes", Json::array({0})}}});
    doc["nodes"] = Json::array({Json{{"name", mesh.name}, {"mesh", written.mesh}}});
    doc["meshes"] = std::move(meshes);
    doc["accessors"] = std::move(b.accessors);
    doc["bufferViews"] = std::move(b.views);
    doc["buffers"] = Json::array({Json{{"byteLength", b.size()}}});
    json = doc.dump(-1, ' ', false, Json::error_handler_t::replace);
    while (json.size() % 4 != 0) json.push_back(' ');
    const std::uint64_t binStart = 12 + 8 + json.size() + 8;
    if (binStart + b.size() > kMaxGlbBytes) {
        result.status = fail(ErrorCode::InvalidValue, "The mesh " + mesh.name + " is too big for one GLB file (4 GiB).");
        return result;
    }
    for (GlbStream& s : written.streams) s.offset += binStart;
    result.streams = std::move(written.streams);
    return result;
}

}

GlbMeshFile buildMeshGlb(const NativeMesh& mesh, std::string* bytes)
{
    Builder b;
    std::string json;
    GlbMeshFile result = planMesh(mesh, b, json);
    if (!result.status.ok() || !bytes) return result;
    bytes->resize(static_cast<std::size_t>(glbSize(json, b)));
    putGlb(json, b, bytes->data());
    return result;
}

GlbMeshFile glbi::planMeshGlb(const NativeMesh& mesh, std::uint64_t& size)
{
    Builder b;
    std::string json;
    GlbMeshFile result = planMesh(mesh, b, json);
    size = result.status.ok() ? glbSize(json, b) : 0;
    return result;
}

GlbMeshFile writeMeshGlb(const NativeMesh& mesh, const fs::path& file)
{
    std::string bytes;
    GlbMeshFile result = buildMeshGlb(mesh, &bytes);
    if (!result.status.ok()) return result;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (const Status w = fileio::writeAtomic(file, bytes); !w.ok()) {
        result.status = fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
        result.streams.clear();
    }
    return result;
}

}
