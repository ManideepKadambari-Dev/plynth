#include "plynth/core/native/GlbReader.h"

#include "GlbInternal.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/GlbWriter.h"

#include <algorithm>
#include <atomic>
#include <nlohmann/json.hpp>

#include <cstring>
#include <deque>
#include <oneapi/tbb/parallel_for.h>
#include <optional>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <type_traits>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::ordered_json;

constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

// A problem found while reading, turned into a Status at the top.
struct Bad {
    std::string message;
    ErrorCode code = ErrorCode::BadFile;
};

// A buffer of the document. One in a file of its own is read when it is first needed.
struct Buffer {
    std::span<const std::byte> bytes;
    std::vector<std::byte> embedded;
    fs::path file;
    std::once_flag once;
    std::unique_ptr<std::byte[]> loaded;
    bool good = true;
};

// The parsed document with its buffers. A GLB's own buffer is a part of the file's bytes, never a copy of them.
struct Doc {
    Json json;
    mutable std::deque<Buffer> buffers; // never moves a buffer; a buffer is read when something first asks for it
    std::map<std::size_t, std::size_t> bufferOfMesh;
    fs::path base;
    fs::path imageFolder;
    std::map<int, fs::path> imageFiles;
    const std::map<std::string, std::string>* textureHashes = nullptr;
    std::map<std::string, std::string> madeHashes; // the texture hashes worked out for this file
};

// Reads 4 bytes as a number.
std::uint32_t get32(const std::byte* p)
{
    std::uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

// The document of a GLB or a text glTF.
void parseContainer(std::span<const std::byte> bytes, Doc& doc, std::span<const std::byte>& bin)
{
    if (bytes.size() >= 12 && get32(bytes.data()) == 0x46546C67) {
        if (get32(bytes.data() + 4) != 2) throw Bad{"This GLB is not version 2.", ErrorCode::UnsupportedVersion};
        const std::uint64_t length = std::min<std::uint64_t>(get32(bytes.data() + 8), bytes.size());
        std::uint64_t at = 12;
        bool haveJson = false;
        while (at + 8 <= length) {
            const std::uint32_t size = get32(bytes.data() + at);
            const std::uint32_t type = get32(bytes.data() + at + 4);
            at += 8;
            if (at + size > length) throw Bad{"A chunk of this GLB runs past the end of the file."};
            if (type == 0x4E4F534A && !haveJson) {
                const char* begin = reinterpret_cast<const char*>(bytes.data() + at);
                doc.json = Json::parse(begin, begin + size, nullptr, false);
                haveJson = true;
            } else if (type == 0x004E4942 && bin.empty()) {
                bin = bytes.subspan(static_cast<std::size_t>(at), size);
            }
            at += (static_cast<std::uint64_t>(size) + 3) & ~3ull;
        }
        if (!haveJson) throw Bad{"This GLB has no JSON chunk."};
    } else {
        const char* begin = reinterpret_cast<const char*>(bytes.data());
        doc.json = Json::parse(begin, begin + bytes.size(), nullptr, false);
    }
    if (doc.json.is_discarded() || !doc.json.is_object()) throw Bad{"This file is not a glTF 2.0 file."};
    std::string version;
    if (doc.json.contains("asset") && doc.json["asset"].is_object()) version = doc.json["asset"].value("version", std::string());
    if (version.empty() || version[0] != '2') throw Bad{"This file is not glTF version 2.", ErrorCode::UnsupportedVersion};
    if (doc.json.contains("extensionsRequired") && doc.json["extensionsRequired"].is_array()) {
        for (const Json& e : doc.json["extensionsRequired"]) {
            const std::string name = e.is_string() ? e.get<std::string>() : std::string();
            if (name == "KHR_draco_mesh_compression" || name == "EXT_meshopt_compression") {
                throw Bad{"This file is compressed with " + name + ", which Plynth cannot read.", ErrorCode::UnsupportedVersion};
            }
        }
    }
}

// The bytes of a buffer. It reads on the calling thread alone, since a thread that waits here must not take up other work.
std::span<const std::byte> bufferBytes(Buffer& buffer)
{
    if (buffer.file.empty()) return buffer.bytes;
    std::call_once(buffer.once, [&] {
        std::error_code ec;
        const std::uintmax_t size = fs::file_size(buffer.file, ec);
        std::ifstream in(buffer.file, std::ios::binary);
        buffer.good = !ec && in;
        if (!buffer.good || size == 0) return;
        buffer.loaded = std::make_unique_for_overwrite<std::byte[]>(static_cast<std::size_t>(size));
        buffer.good = static_cast<bool>(in.read(reinterpret_cast<char*>(buffer.loaded.get()), static_cast<std::streamsize>(size)));
        buffer.bytes = {buffer.loaded.get(), static_cast<std::size_t>(size)};
    });
    if (!buffer.good) throw Bad{"The buffer file " + pathToUtf8(buffer.file) + " could not be read.", ErrorCode::CannotRead};
    return buffer.bytes;
}

// Lists every buffer.
void loadBuffers(Doc& doc, std::span<const std::byte> bin)
{
    if (!doc.json.contains("buffers")) return;
    for (const Json& b : doc.json["buffers"]) {
        const std::size_t index = doc.buffers.size();
        Buffer& buffer = doc.buffers.emplace_back();
        if (b.contains("uri") && b["uri"].is_string()) {
            const std::string uri = b["uri"].get<std::string>();
            if (uri.rfind("data:", 0) == 0) {
                const std::size_t comma = uri.find(',');
                if (comma == std::string::npos || !glbi::base64Decode(std::string_view(uri).substr(comma + 1), buffer.embedded)) {
                    throw Bad{"A buffer of this file has bad embedded data."};
                }
                buffer.bytes = buffer.embedded;
            } else {
                buffer.file = glbi::resolvePath(uri, doc.base);
                if (b.contains("extras") && b["extras"].is_object() && b["extras"].contains("plynth_mesh") && b["extras"]["plynth_mesh"].is_number_unsigned()) {
                    doc.bufferOfMesh[b["extras"]["plynth_mesh"].get<std::size_t>()] = index;
                }
            }
        } else if (index == 0) {
            buffer.bytes = bin;
        }
    }
}

// Where the elements of an accessor lie.
struct AccessorView {
    const std::byte* data = nullptr; // null: all zeros
    std::size_t count = 0;
    std::size_t stride = 0;
    int components = 1;
    int componentType = 5126;
    bool normalized = false;
};

int componentCount(const std::string& type)
{
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16;
    throw Bad{"An accessor has the unknown type " + type + "."};
}

std::size_t componentBytes(int type)
{
    switch (type) {
    case 5120:
    case 5121: return 1;
    case 5122:
    case 5123: return 2;
    case 5125:
    case 5126: return 4;
    default: throw Bad{"An accessor has an unknown component type."};
    }
}

AccessorView accessorView(const Doc& doc, int index)
{
    if (!doc.json.contains("accessors") || index < 0 || static_cast<std::size_t>(index) >= doc.json["accessors"].size()) {
        throw Bad{"An accessor index is out of range."};
    }
    const Json& a = doc.json["accessors"][static_cast<std::size_t>(index)];
    if (a.contains("sparse")) throw Bad{"Sparse accessors are not supported."};
    AccessorView v;
    v.count = a.value("count", std::size_t(0));
    v.components = componentCount(a.value("type", std::string("SCALAR")));
    v.componentType = a.value("componentType", 5126);
    v.normalized = a.value("normalized", false);
    const std::size_t element = componentBytes(v.componentType) * static_cast<std::size_t>(v.components);
    v.stride = element;
    if (!a.contains("bufferView")) return v;
    const int viewIndex = a["bufferView"].get<int>();
    if (!doc.json.contains("bufferViews") || viewIndex < 0 || static_cast<std::size_t>(viewIndex) >= doc.json["bufferViews"].size()) {
        throw Bad{"A buffer view index is out of range."};
    }
    const Json& view = doc.json["bufferViews"][static_cast<std::size_t>(viewIndex)];
    const std::size_t bufferIndex = view.value("buffer", std::size_t(0));
    if (bufferIndex >= doc.buffers.size()) throw Bad{"A buffer index is out of range."};
    const std::span<const std::byte> buffer = bufferBytes(doc.buffers[bufferIndex]);
    const std::size_t byteStride = view.value("byteStride", std::size_t(0));
    if (byteStride != 0) v.stride = byteStride;
    const std::size_t offset = view.value("byteOffset", std::size_t(0)) + a.value("byteOffset", std::size_t(0));
    const std::size_t needed = v.count == 0 ? 0 : offset + (v.count - 1) * v.stride + element;
    if (needed > buffer.size()) throw Bad{"An accessor reaches past the end of its buffer."};
    v.data = buffer.data() + offset;
    return v;
}

double readComponent(const std::byte* p, int type, bool normalized)
{
    switch (type) {
    case 5120: {
        std::int8_t x;
        std::memcpy(&x, p, 1);
        return normalized ? std::max(x / 127.0, -1.0) : x;
    }
    case 5121: {
        std::uint8_t x;
        std::memcpy(&x, p, 1);
        return normalized ? x / 255.0 : x;
    }
    case 5122: {
        std::int16_t x;
        std::memcpy(&x, p, 2);
        return normalized ? std::max(x / 32767.0, -1.0) : x;
    }
    case 5123: {
        std::uint16_t x;
        std::memcpy(&x, p, 2);
        return normalized ? x / 65535.0 : x;
    }
    case 5125: {
        std::uint32_t x;
        std::memcpy(&x, p, 4);
        return x;
    }
    default: {
        float x;
        std::memcpy(&x, p, 4);
        return x;
    }
    }
}

// The bytes of an accessor whose values lie one after another as plain 4 byte numbers of a type, or null when they must be
// turned one by one.
const std::byte* packedBytes(const AccessorView& v, int componentType)
{
    if (!v.data || v.componentType != componentType || v.stride != 4 * static_cast<std::size_t>(v.components)) return nullptr;
    return v.data;
}

// The values of an accessor as floats, count times components of them.
std::vector<float> readFloats(const Doc& doc, int index, int expected)
{
    const AccessorView v = accessorView(doc, index);
    if (v.components != expected) throw Bad{"An accessor has the wrong number of components."};
    std::vector<float> out(v.count * static_cast<std::size_t>(v.components), 0.0f);
    if (!v.data) return out;
    if (const std::byte* packed = packedBytes(v, 5126)) {
        if (!out.empty()) std::memcpy(out.data(), packed, out.size() * sizeof(float));
        return out;
    }
    const std::size_t size = componentBytes(v.componentType);
    for (std::size_t i = 0; i < v.count; ++i) {
        for (std::size_t c = 0; c < static_cast<std::size_t>(v.components); ++c) {
            out[i * static_cast<std::size_t>(v.components) + c] =
                static_cast<float>(readComponent(v.data + i * v.stride + c * size, v.componentType, v.normalized));
        }
    }
    return out;
}

// The values of an index accessor.
std::vector<std::uint32_t> readIndices(const Doc& doc, int index)
{
    const AccessorView v = accessorView(doc, index);
    std::vector<std::uint32_t> out(v.count, 0);
    if (!v.data) return out;
    if (const std::byte* packed = v.components == 1 ? packedBytes(v, 5125) : nullptr) {
        if (!out.empty()) std::memcpy(out.data(), packed, out.size() * sizeof(std::uint32_t));
        return out;
    }
    for (std::size_t i = 0; i < v.count; ++i) {
        out[i] = static_cast<std::uint32_t>(readComponent(v.data + i * v.stride, v.componentType, false));
    }
    return out;
}

// glTF axes back to Plynth's: (x, y, z) becomes (x, -z, y).
std::vector<Float3> fromGltf3(const std::vector<float>& data)
{
    std::vector<Float3> out;
    out.reserve(data.size() / 3);
    for (std::size_t i = 0; i + 2 < data.size(); i += 3) out.push_back(Float3{data[i], -data[i + 2], data[i + 1]});
    return out;
}

// Adds the points of an accessor to a list, turned to Plynth's axes, and gives how many they were.
std::size_t addPoints(const Doc& doc, int index, std::vector<Float3>& list)
{
    const AccessorView v = accessorView(doc, index);
    const std::byte* packed = v.components == 3 ? packedBytes(v, 5126) : nullptr;
    if (!packed) {
        const std::vector<Float3> points = fromGltf3(readFloats(doc, index, 3));
        list.insert(list.end(), points.begin(), points.end());
        return points.size();
    }
    const std::size_t base = list.size();
    list.resize(base + v.count);
    for (std::size_t i = 0; i < v.count; ++i) {
        float c[3];
        std::memcpy(c, packed + i * sizeof c, sizeof c);
        list[base + i] = Float3{c[0], -c[2], c[1]};
    }
    return v.count;
}

// Adds the values of an accessor of 2 or 4 floats to a list as they are, and gives how many they were.
template <typename T>
std::size_t addPlain(const Doc& doc, int index, std::vector<T>& list)
{
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % sizeof(float) == 0);
    constexpr std::size_t parts = sizeof(T) / sizeof(float);
    const std::vector<float> values = readFloats(doc, index, static_cast<int>(parts));
    const std::size_t count = values.size() / parts;
    const std::size_t base = list.size();
    list.resize(base + count);
    if (count > 0) std::memcpy(static_cast<void*>(list.data() + base), values.data(), count * sizeof(T));
    return count;
}

// A number array of fixed size from JSON, or false when it is not one.
template <std::size_t N>
bool readArray(const Json& j, std::array<double, N>& out)
{
    if (!j.is_array() || j.size() != N) return false;
    for (std::size_t i = 0; i < N; ++i) {
        if (!j[i].is_number()) return false;
        out[i] = j[i].get<double>();
    }
    return true;
}

// The extras object of a JSON item, or an empty object.
const Json& extrasOf(const Json& item)
{
    static const Json none = Json::object();
    if (item.is_object() && item.contains("extras") && item["extras"].is_object()) return item["extras"];
    return none;
}

// The name of a JSON item, or a fallback.
std::string nameOf(const Json& item, const std::string& fallback)
{
    if (item.is_object() && item.contains("name") && item["name"].is_string()) return item["name"].get<std::string>();
    return fallback;
}

// Writes bytes of an embedded image once into the image folder. Empty path when there is no folder.
fs::path writeImage(const Doc& doc, int image, const char* bytes, std::size_t size, const std::string& mime)
{
    if (doc.imageFolder.empty()) return {};
    std::error_code ec;
    fs::create_directories(doc.imageFolder, ec);
    const fs::path file = doc.imageFolder / pathFromUtf8("image_" + std::to_string(image) + (mime == "image/jpeg" ? ".jpg" : ".png"));
    std::ofstream out(file, std::ios::binary);
    out.write(bytes, static_cast<std::streamsize>(size));
    out.close();
    return file;
}

// The file of an image: a file next to the glTF, or the bytes written once into the image folder.
fs::path imageFile(Doc& doc, int image)
{
    if (const auto found = doc.imageFiles.find(image); found != doc.imageFiles.end()) return found->second;
    fs::path result;
    if (doc.json.contains("images") && image >= 0 && static_cast<std::size_t>(image) < doc.json["images"].size()) {
        const Json& im = doc.json["images"][static_cast<std::size_t>(image)];
        if (im.contains("uri") && im["uri"].is_string()) {
            const std::string uri = im["uri"].get<std::string>();
            if (uri.rfind("data:", 0) == 0) {
                const std::size_t comma = uri.find(',');
                std::vector<std::byte> data;
                if (comma != std::string::npos && glbi::base64Decode(std::string_view(uri).substr(comma + 1), data)) {
                    const std::string mime = uri.find("image/jpeg") != std::string::npos ? "image/jpeg" : "image/png";
                    result = writeImage(doc, image, reinterpret_cast<const char*>(data.data()), data.size(), mime);
                }
            } else {
                result = glbi::resolvePath(uri, doc.base);
            }
        } else if (im.contains("bufferView")) {
            const int viewIndex = im["bufferView"].get<int>();
            if (doc.json.contains("bufferViews") && viewIndex >= 0 && static_cast<std::size_t>(viewIndex) < doc.json["bufferViews"].size()) {
                const Json& view = doc.json["bufferViews"][static_cast<std::size_t>(viewIndex)];
                const std::size_t bufferIndex = view.value("buffer", std::size_t(0));
                const std::size_t offset = view.value("byteOffset", std::size_t(0));
                const std::size_t length = view.value("byteLength", std::size_t(0));
                const std::span<const std::byte> buffer = bufferIndex < doc.buffers.size() ? bufferBytes(doc.buffers[bufferIndex]) : std::span<const std::byte>();
                if (offset + length <= buffer.size() && !buffer.empty()) {
                    result = writeImage(doc, image, reinterpret_cast<const char*>(buffer.data() + offset), length,
                                        im.value("mimeType", std::string("image/png")));
                }
            }
        }
    }
    doc.imageFiles[image] = result;
    return result;
}

// A library texture for a file. The hash is the first 16 digits of the file's SHA-256.
LibraryTexture textureOfFile(const Doc& doc, const fs::path& file, const std::string& role, const std::string& colourSpace)
{
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.colourSpace = colourSpace;
    const auto known = doc.textureHashes ? doc.textureHashes->find(pathToUtf8(file.lexically_normal())) : std::map<std::string, std::string>::const_iterator{};
    if (doc.textureHashes && known != doc.textureHashes->end()) {
        t.hash = known->second;
    } else {
        const FileHash hash = sha256OfFile(file);
        if (hash.status.ok() && hash.sha256.size() >= 16) t.hash = hash.sha256.substr(0, 16);
    }
    const glbi::ImageFacts facts = glbi::imageFactsOf(file);
    t.width = facts.width;
    t.height = facts.height;
    t.bits = facts.bits;
    return t;
}

// The image index a glTF texture reference points at, or -1.
int imageOfTextureRef(const Doc& doc, const Json& ref)
{
    if (!ref.is_object() || !ref.contains("index") || !doc.json.contains("textures")) return -1;
    const int texture = ref["index"].get<int>();
    if (texture < 0 || static_cast<std::size_t>(texture) >= doc.json["textures"].size()) return -1;
    const Json& t = doc.json["textures"][static_cast<std::size_t>(texture)];
    return t.contains("source") && t["source"].is_number_integer() ? t["source"].get<int>() : -1;
}

// What was read of the materials.
struct MaterialRead {
    std::vector<NativeMaterial> materials; // the ones that go into the scene, in file order
    std::vector<std::string> slotOf;       // for each glTF material, its slot name
};

// Works out the hashes of the textures the materials name without one, each file once and side by side.
void hashTextures(Doc& doc)
{
    std::map<std::string, fs::path> files;
    for (const Json& m : doc.json["materials"]) {
        const Json& x = extrasOf(m);
        if (!x.contains("plynth_textures") || !x["plynth_textures"].is_array()) continue;
        for (const Json& t : x["plynth_textures"]) {
            if (!t.is_object() || !t.value("hash", std::string()).empty()) continue;
            const fs::path file = glbi::resolvePlainPath(t.value("file", std::string()), doc.base);
            if (file.empty()) continue;
            const std::string name = pathToUtf8(file.lexically_normal());
            if (doc.textureHashes && doc.textureHashes->count(name) != 0) continue;
            files.emplace(name, file);
        }
    }
    std::vector<std::pair<std::string, fs::path>> list(files.begin(), files.end());
    std::vector<std::string> hashes(list.size());
    tbb::parallel_for(std::size_t(0), list.size(), [&](std::size_t i) {
        const FileHash hash = sha256OfFile(list[i].second);
        if (hash.status.ok() && hash.sha256.size() >= 16) hashes[i] = hash.sha256.substr(0, 16);
    });
    for (std::size_t i = 0; i < list.size(); ++i) doc.madeHashes[list[i].first] = hashes[i];
}

MaterialRead readMaterials(Doc& doc)
{
    MaterialRead out;
    if (!doc.json.contains("materials") || !doc.json["materials"].is_array()) return out;
    hashTextures(doc);
    std::set<std::string> keys;
    std::size_t number = 0;
    for (const Json& m : doc.json["materials"]) {
        const Json& x = extrasOf(m);
        NativeMaterial mat;
        mat.key = x.contains("plynth_key") && x["plynth_key"].is_string() ? x["plynth_key"].get<std::string>()
                                                                          : nameOf(m, "material_" + std::to_string(number));
        mat.slot = x.contains("plynth_slot") && x["plynth_slot"].is_string() ? x["plynth_slot"].get<std::string>() : mat.key;
        out.slotOf.push_back(mat.slot);
        ++number;
        if (x.value("plynth_synthetic", false)) continue;
        if (x.contains("plynth_library") && x["plynth_library"].is_string()) mat.library = x["plynth_library"].get<std::string>();
        if (x.contains("plynth_surface") && x["plynth_surface"].is_string()) mat.surface = x["plynth_surface"].get<std::string>();
        mat.tileSize = x.value("plynth_tile_size", 1.0);
        const Json pbr = m.contains("pbrMetallicRoughness") && m["pbrMetallicRoughness"].is_object() ? m["pbrMetallicRoughness"] : Json::object();
        std::array<double, 4> colour{1, 1, 1, 1};
        if (pbr.contains("baseColorFactor")) readArray<4>(pbr["baseColorFactor"], colour);
        for (std::size_t i = 0; i < 4; ++i) mat.baseColour[i] = static_cast<float>(colour[i]);
        mat.metallic = pbr.value("metallicFactor", 1.0f);
        mat.roughness = pbr.value("roughnessFactor", 1.0f);
        std::array<double, 3> emission{0, 0, 0};
        if (x.contains("plynth_emission")) {
            readArray<3>(x["plynth_emission"], emission);
        } else if (m.contains("emissiveFactor")) {
            readArray<3>(m["emissiveFactor"], emission);
        }
        for (std::size_t i = 0; i < 3; ++i) mat.emission[i] = static_cast<float>(emission[i]);
        if (x.contains("plynth_emission_strength") && x["plynth_emission_strength"].is_number()) {
            mat.emissionStrength = x["plynth_emission_strength"].get<float>();
        } else if (m.contains("extensions") && m["extensions"].contains("KHR_materials_emissive_strength")) {
            mat.emissionStrength = m["extensions"]["KHR_materials_emissive_strength"].value("emissiveStrength", 1.0f);
        } else {
            mat.emissionStrength = (emission[0] > 0 || emission[1] > 0 || emission[2] > 0) ? 1.0f : 0.0f;
        }
        const std::string mode = m.value("alphaMode", std::string("OPAQUE"));
        mat.alpha = mode == "MASK" ? NativeAlpha::Mask : (mode == "BLEND" ? NativeAlpha::Blend : NativeAlpha::Opaque);
        mat.alphaCutoff = m.value("alphaCutoff", 0.5f);
        mat.doubleSided = m.value("doubleSided", false);

        if (x.contains("plynth_textures") && x["plynth_textures"].is_array()) {
            for (const Json& t : x["plynth_textures"]) {
                if (!t.is_object()) continue;
                LibraryTexture lt;
                lt.hash = t.value("hash", std::string());
                lt.file = glbi::resolvePlainPath(t.value("file", std::string()), doc.base);
                lt.role = t.value("role", std::string());
                lt.colourSpace = t.value("colour_space", std::string("linear"));
                lt.bits = t.value("bits", 8);
                lt.width = t.value("width", 0);
                lt.height = t.value("height", 0);
                // A texture the build wrote without its hash (the native build does not hash its files) gets it here, since
                // the export names, links and de-duplicates every texture by content hash.
                if (lt.hash.empty() && !lt.file.empty()) {
                    const std::string name = pathToUtf8(lt.file.lexically_normal());
                    const auto known = doc.textureHashes ? doc.textureHashes->find(name) : std::map<std::string, std::string>::const_iterator{};
                    if (doc.textureHashes && known != doc.textureHashes->end()) lt.hash = known->second;
                    else lt.hash = doc.madeHashes[name];
                }
                if ((lt.width < 1 || lt.height < 1) && !lt.file.empty()) {
                    const glbi::ImageFacts facts = glbi::imageFactsOf(lt.file);
                    lt.width = facts.width;
                    lt.height = facts.height;
                    lt.bits = facts.bits;
                }
                mat.textures.push_back(std::move(lt));
            }
        } else {
            const auto add = [&](const Json& ref, const char* role, const char* space) {
                const int image = imageOfTextureRef(doc, ref);
                if (image < 0) return;
                const fs::path file = imageFile(doc, image);
                if (!file.empty()) mat.textures.push_back(textureOfFile(doc, file, role, space));
            };
            if (pbr.contains("baseColorTexture")) add(pbr["baseColorTexture"], "base_color", "srgb");
            if (m.contains("normalTexture")) add(m["normalTexture"], "normal", "linear");
            const int rough = pbr.contains("metallicRoughnessTexture") ? imageOfTextureRef(doc, pbr["metallicRoughnessTexture"]) : -1;
            const int occlusion = m.contains("occlusionTexture") ? imageOfTextureRef(doc, m["occlusionTexture"]) : -1;
            if (rough >= 0 && rough == occlusion) {
                add(pbr["metallicRoughnessTexture"], "orm", "linear");
            } else {
                if (rough >= 0) add(pbr["metallicRoughnessTexture"], "metallic_roughness", "linear");
                if (occlusion >= 0) add(m["occlusionTexture"], "occlusion", "linear");
            }
            if (m.contains("emissiveTexture")) add(m["emissiveTexture"], "emission", "srgb");
        }
        mat.hash = x.contains("plynth_hash") && x["plynth_hash"].is_string() ? x["plynth_hash"].get<std::string>() : glbi::materialHashOf(mat);
        if (!keys.insert(mat.key).second) continue;
        out.materials.push_back(std::move(mat));
    }
    return out;
}

// Smooth normals from the triangles, each weighted by its area.
std::vector<Float3> smoothNormals(const std::vector<Float3>& positions, const std::vector<std::uint32_t>& indices)
{
    std::vector<double> sum(positions.size() * 3, 0.0);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const Float3& a = positions[indices[i]];
        const Float3& b = positions[indices[i + 1]];
        const Float3& c = positions[indices[i + 2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        for (std::size_t k = 0; k < 3; ++k) {
            sum[indices[i + k] * 3 + 0] += nx;
            sum[indices[i + k] * 3 + 1] += ny;
            sum[indices[i + k] * 3 + 2] += nz;
        }
    }
    std::vector<Float3> out(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        double len = std::sqrt(sum[i * 3] * sum[i * 3] + sum[i * 3 + 1] * sum[i * 3 + 1] + sum[i * 3 + 2] * sum[i * 3 + 2]);
        if (len == 0.0) len = 1.0;
        out[i] = Float3{static_cast<float>(sum[i * 3] / len), static_cast<float>(sum[i * 3 + 1] / len), static_cast<float>(sum[i * 3 + 2] / len)};
    }
    return out;
}

// Triangle indices of a primitive mode: 4 triangles, 5 strip, 6 fan. Empty for any other mode.
std::vector<std::uint32_t> triangulate(const std::vector<std::uint32_t>& in, int mode)
{
    std::vector<std::uint32_t> out;
    if (mode == 4) {
        out.assign(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(in.size() / 3 * 3));
    } else if (mode == 5) {
        for (std::size_t i = 2; i < in.size(); ++i) {
            if (i % 2 == 0) out.insert(out.end(), {in[i - 2], in[i - 1], in[i]});
            else out.insert(out.end(), {in[i - 1], in[i - 2], in[i]});
        }
    } else if (mode == 6) {
        for (std::size_t i = 2; i < in.size(); ++i) out.insert(out.end(), {in[0], in[i - 1], in[i]});
    }
    return out;
}

// One glTF mesh as a NativeMesh. False when it is a helper mesh (a level of detail or a hull) the scene does not hold.
bool readMesh(const Doc& doc, const Json& gm, std::size_t number, const std::vector<std::string>& slotOf, const GlbReadOptions& options,
              NativeMesh& mesh)
{
    const Json& x = extrasOf(gm);
    if (x.contains("plynth_lod_of") || x.contains("plynth_hull_of")) return false;
    mesh = NativeMesh{};
    mesh.name = nameOf(gm, "mesh_" + std::to_string(number));
    if (!gm.contains("primitives") || !gm["primitives"].is_array()) throw Bad{"The mesh " + mesh.name + " has no primitives."};

    std::map<std::array<int, 13>, std::size_t> blocks;
    bool allNormals = true;
    bool allTangents = true;
    std::vector<std::vector<Float2>> uv(8);
    std::array<bool, 8> usedSet{};
    std::vector<Float3> normals;
    std::vector<Float4> tangents;
    // The colour layers Plynth writes, each clean on the points of a primitive without it.
    struct Layer {
        std::string_view attribute;
        std::size_t key;
        Float4 clean;
        bool used = false;
        std::vector<Float4> values;
    };
    std::array<Layer, 2> layers{Layer{kGlbShapeAttribute, 11, Float4{1.0f, 0.5f, 1.0f, 1.0f}, false, {}},
                                Layer{kGlbWeatheringAttribute, 12, Float4{0.0f, 0.0f, 0.0f, 1.0f}, false, {}}};

    for (const Json& prim : gm["primitives"]) {
        const int mode = prim.value("mode", 4);
        if (mode != 4 && mode != 5 && mode != 6) continue;
        if (!prim.contains("attributes") || !prim["attributes"].contains("POSITION")) {
            throw Bad{"A primitive of " + mesh.name + " has no positions."};
        }
        const Json& attrs = prim["attributes"];
        std::array<int, 13> key;
        key.fill(-1);
        key[0] = attrs["POSITION"].get<int>();
        if (attrs.contains("NORMAL")) key[1] = attrs["NORMAL"].get<int>();
        if (attrs.contains("TANGENT")) key[2] = attrs["TANGENT"].get<int>();
        for (std::size_t s = 0; s < 8; ++s) {
            const std::string name = "TEXCOORD_" + std::to_string(s);
            if (attrs.contains(name)) key[3 + s] = attrs[name].get<int>();
        }
        for (const Layer& layer : layers) {
            const std::string name(layer.attribute);
            if (attrs.contains(name)) key[layer.key] = attrs[name].get<int>();
        }
        std::size_t base = 0;
        std::size_t pointCount = 0;
        if (const auto found = blocks.find(key); found != blocks.end()) {
            base = found->second;
            pointCount = accessorView(doc, key[0]).count;
        } else {
            base = mesh.positions.size();
            pointCount = addPoints(doc, key[0], mesh.positions);
            if (key[1] >= 0) {
                if (addPoints(doc, key[1], normals) != pointCount) throw Bad{"The normals of " + mesh.name + " do not match its points."};
            } else {
                allNormals = false;
                normals.insert(normals.end(), pointCount, Float3{});
            }
            if (key[2] >= 0) {
                const std::vector<float> t = readFloats(doc, key[2], 4);
                if (t.size() / 4 != pointCount) throw Bad{"The tangents of " + mesh.name + " do not match its points."};
                tangents.reserve(tangents.size() + pointCount);
                for (std::size_t i = 0; i + 3 < t.size(); i += 4) tangents.push_back(Float4{t[i], -t[i + 2], t[i + 1], t[i + 3]});
            } else {
                allTangents = false;
                tangents.insert(tangents.end(), pointCount, Float4{});
            }
            for (std::size_t s = 0; s < 8; ++s) {
                if (key[3 + s] < 0) continue;
                usedSet[s] = true;
                uv[s].resize(base, Float2{});
                if (addPlain(doc, key[3 + s], uv[s]) != pointCount) throw Bad{"The UVs of " + mesh.name + " do not match its points."};
            }
            for (std::size_t s = 0; s < 8; ++s) {
                if (usedSet[s]) uv[s].resize(mesh.positions.size(), Float2{});
            }
            for (Layer& layer : layers) {
                if (key[layer.key] < 0) {
                    layer.values.insert(layer.values.end(), pointCount, layer.clean);
                    continue;
                }
                if (addPlain(doc, key[layer.key], layer.values) != pointCount) throw Bad{"The colours of " + mesh.name + " do not match its points."};
                layer.used = true;
            }
            blocks[key] = base;
        }
        std::vector<std::uint32_t> indices;
        if (prim.contains("indices")) {
            indices = readIndices(doc, prim["indices"].get<int>());
        } else {
            indices.resize(pointCount);
            for (std::size_t i = 0; i < pointCount; ++i) indices[i] = static_cast<std::uint32_t>(i);
        }
        if (mode != 4 || indices.size() % 3 != 0) indices = triangulate(indices, mode);
        if (base != 0) {
            for (std::uint32_t& index : indices) index += static_cast<std::uint32_t>(base);
        }
        NativeSubmesh sub;
        sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
        sub.indexCount = static_cast<std::uint32_t>(indices.size());
        const Json& px = extrasOf(prim);
        if (px.contains("plynth_slot") && px["plynth_slot"].is_string()) {
            sub.slot = px["plynth_slot"].get<std::string>();
        } else if (prim.contains("material") && prim["material"].is_number_integer()) {
            const int mi = prim["material"].get<int>();
            if (mi >= 0 && static_cast<std::size_t>(mi) < slotOf.size()) sub.slot = slotOf[static_cast<std::size_t>(mi)];
        }
        if (mesh.indices.empty()) mesh.indices = std::move(indices);
        else mesh.indices.insert(mesh.indices.end(), indices.begin(), indices.end());
        if (sub.indexCount > 0) mesh.submeshes.push_back(std::move(sub));
    }
    if (mesh.positions.empty() || mesh.indices.empty()) throw Bad{"The mesh " + mesh.name + " has no triangles."};
    for (const std::uint32_t index : mesh.indices) {
        if (index >= mesh.positions.size()) throw Bad{"The mesh " + mesh.name + " has an index past its points."};
    }
    mesh.normals = allNormals ? std::move(normals) : smoothNormals(mesh.positions, mesh.indices);
    if (allTangents) mesh.tangents = std::move(tangents);
    if (layers[0].used) mesh.colours = std::move(layers[0].values);
    if (layers[1].used) mesh.weathering = std::move(layers[1].values);
    std::size_t sets = 0;
    for (std::size_t s = 0; s < 8; ++s) {
        if (usedSet[s]) sets = s + 1;
    }
    for (std::size_t s = 0; s < sets; ++s) {
        uv[s].resize(mesh.positions.size(), Float2{});
        mesh.uvs.push_back(std::move(uv[s]));
    }

    if (x.contains("plynth_collision") && x["plynth_collision"].is_string()) {
        if (const auto kind = assemblyCollisionFromName(x["plynth_collision"].get<std::string>())) mesh.collision = *kind;
    }
    mesh.translucent = x.value("plynth_translucent", false);
    if (options.hulls && x.contains("plynth_hulls") && x["plynth_hulls"].is_array()) {
        for (const Json& h : x["plynth_hulls"]) mesh.hulls.push_back(fromGltf3(readFloats(doc, h.get<int>(), 3)));
    }
    if (options.lods && x.contains("plynth_lods") && x["plynth_lods"].is_array()) {
        for (const Json& l : x["plynth_lods"]) {
            NativeLod lod;
            lod.indices = readIndices(doc, l.value("indices", 0));
            for (const std::uint32_t index : lod.indices) {
                if (index >= mesh.positions.size()) throw Bad{"A level of detail of " + mesh.name + " has an index past its points."};
            }
            if (l.contains("submeshes") && l["submeshes"].is_array()) {
                for (const Json& s : l["submeshes"]) {
                    if (!s.is_array() || s.size() != 3) continue;
                    lod.submeshes.push_back(NativeSubmesh{s[0].get<std::uint32_t>(), s[1].get<std::uint32_t>(), s[2].get<std::string>()});
                }
            }
            lod.error = l.value("error", 0.0f);
            mesh.lods.push_back(std::move(lod));
        }
    }
    setMeshHash(mesh);
    return true;
}

// The matrix of a node, in glTF axes, before its parent's.
NativeMatrix localMatrix(const Json& node)
{
    if (node.contains("matrix") && node["matrix"].is_array() && node["matrix"].size() == 16) {
        NativeMatrix m{};
        for (std::size_t i = 0; i < 16; ++i) m[i] = node["matrix"][i].get<double>();
        return m;
    }
    std::array<double, 3> t{0, 0, 0}, s{1, 1, 1};
    std::array<double, 4> q{0, 0, 0, 1};
    if (node.contains("translation")) readArray<3>(node["translation"], t);
    if (node.contains("rotation")) readArray<4>(node["rotation"], q);
    if (node.contains("scale")) readArray<3>(node["scale"], s);
    return glbi::matrixFromTrs(t, q, s);
}

// What a node's extras say about the instance.
void applyInstanceExtras(const Json& x, NativeInstance& inst)
{
    const auto text = [&](const char* key, std::string& out) {
        if (x.contains(key) && x[key].is_string()) out = x[key].get<std::string>();
    };
    text("plynth_object", inst.object);
    text("plynth_kind", inst.kind);
    text("plynth_id", inst.id);
    text("plynth_floor", inst.floor);
    text("plynth_group", inst.group);
    inst.interior = x.value("plynth_interior", false);
    if (x.contains("plynth_materials") && x["plynth_materials"].is_array()) {
        for (const Json& m : x["plynth_materials"]) inst.materials.push_back(m.is_string() ? m.get<std::string>() : std::string());
    }
    if (x.contains("plynth_custom_data") && x["plynth_custom_data"].is_array()) {
        for (const Json& v : x["plynth_custom_data"]) inst.customData.push_back(v.get<double>());
    }
    if (x.contains("plynth_tags") && x["plynth_tags"].is_array()) {
        for (const Json& t : x["plynth_tags"]) inst.tags.push_back(t.get<std::string>());
    }
    if (x.contains("plynth_distance") && x["plynth_distance"].is_array() && x["plynth_distance"].size() == 2) {
        inst.minDistance = x["plynth_distance"][0].get<double>();
        inst.maxDistance = x["plynth_distance"][1].get<double>();
    }
    if (x.contains("plynth_opening") && x["plynth_opening"].is_object()) {
        const Json& o = x["plynth_opening"];
        NativeOpening opening;
        opening.opening = o.value("id", std::string());
        std::array<double, 3> hinge{0, 0, 0};
        if (o.contains("hinge")) readArray<3>(o["hinge"], hinge);
        opening.hinge = Vec3{hinge[0], hinge[1], hinge[2]};
        opening.openAngle = o.value("open_angle", 90.0);
        opening.door = o.value("door", true);
        inst.opening = opening;
    }
    if (x.contains("plynth_library") && x["plynth_library"].is_object()) {
        const Json& l = x["plynth_library"];
        inst.library = NativeLibrarySource{l.value("asset", std::string()), l.value("variant", std::string()), l.value("key", std::string())};
    }
    if (x.contains("plynth_matrix") && x["plynth_matrix"].is_array() && x["plynth_matrix"].size() == 16) {
        for (std::size_t i = 0; i < 16; ++i) inst.transform[i] = x["plynth_matrix"][i].get<double>();
    }
}

GlbRead readDoc(Doc& doc, std::span<const std::byte> bin, const GlbReadOptions& options, const std::string& fallbackName)
{
    GlbRead result;
    try {
        loadBuffers(doc, bin);
        NativeScene& scene = result.scene;
        scene.building = fallbackName;

        const Json& asset = doc.json["asset"];
        Json plynth = Json::object();
        if (asset.is_object() && asset.contains("extras") && asset["extras"].is_object() && asset["extras"].contains("plynth") &&
            asset["extras"]["plynth"].is_object()) {
            plynth = asset["extras"]["plynth"];
        }
        if (!plynth.empty()) {
            if (plynth.value("version", 1) > kPlynthGlbVersion) {
                throw Bad{"This file was written by a newer Plynth.", ErrorCode::UnsupportedVersion};
            }
            scene.building = plynth.value("building", scene.building);
            if (plynth.contains("floors") && plynth["floors"].is_array()) {
                for (const Json& f : plynth["floors"]) {
                    scene.floors.push_back(
                        NativeFloor{f.value("id", std::string()), f.value("name", std::string()), f.value("elevation", 0.0), f.value("top", 0.0)});
                }
            }
            if (plynth.contains("tags") && plynth["tags"].is_array()) {
                for (const Json& t : plynth["tags"]) scene.tags.push_back(t.get<std::string>());
            }
            if (plynth.contains("lighting") && plynth["lighting"].is_object()) {
                const Json& lj = plynth["lighting"];
                const auto triple = [](const Json& v, std::array<double, 3>& out) {
                    if (!v.is_array() || v.size() != 3) return;
                    for (std::size_t i = 0; i < 3; ++i) out[i] = v[i].get<double>();
                };
                NativeLighting lighting;
                if (lj.contains("sun") && lj["sun"].is_object()) {
                    NativeSun sun;
                    triple(lj["sun"].value("direction", Json()), sun.direction);
                    sun.energy = lj["sun"].value("energy", sun.energy);
                    sun.azimuth = lj["sun"].value("azimuth", sun.azimuth);
                    sun.elevation = lj["sun"].value("elevation", sun.elevation);
                    lighting.sun = sun;
                }
                if (lj.contains("sky") && lj["sky"].is_object()) {
                    NativeSky sky;
                    sky.strength = lj["sky"].value("strength", sky.strength);
                    triple(lj["sky"].value("top", Json()), sky.topColour);
                    triple(lj["sky"].value("horizon", Json()), sky.horizonColour);
                    lighting.sky = sky;
                }
                scene.lighting = lighting;
            }
            ExportAssembly holder;
            holder.building = scene.building;
            Json skeleton = exportAssemblyToJson(holder);
            skeleton["components"] = plynth.contains("others") ? plynth["others"] : Json::array();
            if (plynth.contains("glow") && plynth["glow"].is_array() && !plynth["glow"].empty()) skeleton["glow"] = plynth["glow"];
            const ExportAssemblyRead assembly = exportAssemblyFromJson(skeleton);
            if (!assembly.status.ok()) throw Bad{"The lights and markers in this file are not valid: " + assembly.status.message};
            scene.others = assembly.assembly.components;
            scene.glow = assembly.assembly.glow;
        }

        MaterialRead materials = readMaterials(doc);
        scene.materials = std::move(materials.materials);

        std::vector<std::size_t> meshIndex;
        if (doc.json.contains("meshes") && doc.json["meshes"].is_array()) {
            // The meshes are read side by side (each is independent), then added in file order so the result is the same.
            const Json& list = doc.json["meshes"];
            std::vector<NativeMesh> read(list.size());
            std::vector<char> usable(list.size(), 0);
            std::vector<std::optional<Bad>> problems(list.size());
            std::vector<char> wanted;
            if (!options.skipKinds.empty() && doc.json.contains("nodes") && doc.json["nodes"].is_array()) {
                wanted.assign(list.size(), 0);
                for (const Json& node : doc.json["nodes"]) {
                    if (!node.contains("mesh") || !node["mesh"].is_number_integer()) continue;
                    const int m = node["mesh"].get<int>();
                    if (m < 0 || static_cast<std::size_t>(m) >= list.size()) continue;
                    const Json& x = extrasOf(node);
                    const std::string kind = x.contains("plynth_kind") && x["plynth_kind"].is_string() ? x["plynth_kind"].get<std::string>() : "item";
                    if (std::find(options.skipKinds.begin(), options.skipKinds.end(), kind) == options.skipKinds.end()) wanted[static_cast<std::size_t>(m)] = 1;
                }
            }
            tbb::parallel_for(std::size_t(0), list.size(), [&](std::size_t number) {
                if (!wanted.empty() && !wanted[number]) return;
                try {
                    usable[number] = readMesh(doc, list[number], number, materials.slotOf, options, read[number]) ? 1 : 0;
                } catch (const Bad& bad) {
                    problems[number] = bad;
                }
                // The data of this mesh alone is not needed any more.
                if (const auto own = doc.bufferOfMesh.find(number); own != doc.bufferOfMesh.end()) {
                    Buffer& buffer = doc.buffers[own->second];
                    buffer.bytes = {};
                    buffer.loaded.reset();
                }
            });
            for (std::size_t number = 0; number < list.size(); ++number) {
                if (problems[number]) throw *problems[number];
                meshIndex.push_back(usable[number] ? addSceneMesh(scene, std::move(read[number])) : kNone);
            }
        }

        const Json emptyArray = Json::array();
        const Json& nodes = doc.json.contains("nodes") && doc.json["nodes"].is_array() ? doc.json["nodes"] : emptyArray;
        std::vector<int> roots;
        if (doc.json.contains("scenes") && doc.json["scenes"].is_array() && !doc.json["scenes"].empty()) {
            const std::size_t sceneIndex = std::min<std::size_t>(doc.json.value("scene", std::size_t(0)), doc.json["scenes"].size() - 1);
            const Json& s = doc.json["scenes"][sceneIndex];
            if (s.contains("nodes") && s["nodes"].is_array()) {
                for (const Json& n : s["nodes"]) roots.push_back(n.get<int>());
            }
        } else {
            std::set<int> children;
            for (const Json& n : nodes) {
                if (n.contains("children") && n["children"].is_array()) {
                    for (const Json& c : n["children"]) children.insert(c.get<int>());
                }
            }
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (children.count(static_cast<int>(i)) == 0) roots.push_back(static_cast<int>(i));
            }
        }

        const auto addInstance = [&](std::size_t mesh, const NativeMatrix& worldGltf, const Json& x, const std::string& nodeName) {
            NativeInstance inst;
            inst.mesh = mesh;
            inst.transform = glbi::matrixFromGltf(worldGltf);
            inst.object = nodeName.empty() ? scene.meshes[mesh].name : nodeName;
            inst.kind = "item";
            inst.group = "props";
            applyInstanceExtras(x, inst);
            scene.instances.push_back(std::move(inst));
        };

        std::set<int> visiting;
        std::function<void(int, const NativeMatrix&)> visit = [&](int index, const NativeMatrix& parent) {
            if (index < 0 || static_cast<std::size_t>(index) >= nodes.size() || !visiting.insert(index).second) return;
            const Json& node = nodes[static_cast<std::size_t>(index)];
            const NativeMatrix world = glbi::multiply(parent, localMatrix(node));
            if (node.contains("mesh") && node["mesh"].is_number_integer()) {
                const int m = node["mesh"].get<int>();
                if (m >= 0 && static_cast<std::size_t>(m) < meshIndex.size() && meshIndex[static_cast<std::size_t>(m)] != kNone) {
                    const std::size_t mesh = meshIndex[static_cast<std::size_t>(m)];
                    const std::string name = nameOf(node, std::string());
                    const Json& x = extrasOf(node);
                    const bool gpu = node.contains("extensions") && node["extensions"].is_object() &&
                                     node["extensions"].contains("EXT_mesh_gpu_instancing") &&
                                     node["extensions"]["EXT_mesh_gpu_instancing"].contains("attributes");
                    if (gpu) {
                        const Json& a = node["extensions"]["EXT_mesh_gpu_instancing"]["attributes"];
                        std::vector<float> t, r, s;
                        if (a.contains("TRANSLATION")) t = readFloats(doc, a["TRANSLATION"].get<int>(), 3);
                        if (a.contains("ROTATION")) r = readFloats(doc, a["ROTATION"].get<int>(), 4);
                        if (a.contains("SCALE")) s = readFloats(doc, a["SCALE"].get<int>(), 3);
                        const std::size_t count = !t.empty() ? t.size() / 3 : (!r.empty() ? r.size() / 4 : s.size() / 3);
                        const Json& per = x.contains("plynth_instances") && x["plynth_instances"].is_array() ? x["plynth_instances"] : emptyArray;
                        for (std::size_t i = 0; i < count; ++i) {
                            std::array<double, 3> tt{0, 0, 0}, ss{1, 1, 1};
                            std::array<double, 4> qq{0, 0, 0, 1};
                            if (!t.empty()) tt = {t[i * 3], t[i * 3 + 1], t[i * 3 + 2]};
                            if (!r.empty()) qq = {r[i * 4], r[i * 4 + 1], r[i * 4 + 2], r[i * 4 + 3]};
                            if (!s.empty()) ss = {s[i * 3], s[i * 3 + 1], s[i * 3 + 2]};
                            const NativeMatrix w = glbi::multiply(world, glbi::matrixFromTrs(tt, qq, ss));
                            addInstance(mesh, w, i < per.size() ? per[i] : Json::object(), name);
                        }
                    } else {
                        addInstance(mesh, world, x, name);
                    }
                }
            }
            if (node.contains("children") && node["children"].is_array()) {
                for (const Json& c : node["children"]) visit(c.get<int>(), world);
            }
            visiting.erase(index);
        };
        for (const int root : roots) visit(root, kNativeIdentity);
    } catch (const Bad& bad) {
        result.status = fail(bad.code, bad.message);
        result.scene = NativeScene{};
    } catch (const nlohmann::json::exception& e) {
        result.status = fail(ErrorCode::BadFile, std::string("This file is not a valid glTF: ") + e.what());
        result.scene = NativeScene{};
    }
    return result;
}

// Reads the bytes of a file. The hashes worked out from texture files go into made when it is given.
GlbRead readBytes(std::span<const std::byte> bytes, const fs::path& base, const GlbReadOptions& options, const std::string& name,
                  std::map<std::string, std::string>* made = nullptr)
{
    Doc doc;
    doc.base = base;
    doc.imageFolder = options.imageFolder;
    doc.textureHashes = options.textureHashes;
    std::span<const std::byte> bin;
    try {
        parseContainer(bytes, doc, bin);
    } catch (const Bad& bad) {
        GlbRead result;
        result.status = fail(bad.code, bad.message);
        return result;
    } catch (const nlohmann::json::exception& e) {
        GlbRead result;
        result.status = fail(ErrorCode::BadFile, std::string("This file is not a valid glTF: ") + e.what());
        return result;
    }
    GlbRead result = readDoc(doc, bin, options, name);
    if (made) *made = std::move(doc.madeHashes);
    return result;
}

}

namespace {

// Reads a whole file into memory, a big one in pieces side by side. False when a piece could not be read.
bool readWhole(const fs::path& file, std::byte* out, std::uint64_t size)
{
    constexpr std::uint64_t piece = 16ull * 1024 * 1024;
    const std::uint64_t pieces = (size + piece - 1) / piece;
    std::atomic<bool> good{true};
    tbb::parallel_for(std::uint64_t(0), pieces, [&](std::uint64_t i) {
        const std::uint64_t at = i * piece;
        const std::uint64_t length = std::min(piece, size - at);
        std::ifstream in(file, std::ios::binary);
        if (!in || !in.seekg(static_cast<std::streamoff>(at)) ||
            !in.read(reinterpret_cast<char*>(out + at), static_cast<std::streamsize>(length))) {
            good = false;
        }
    });
    return good;
}

}

GlbRead readGlbFromMemory(std::span<const std::byte> bytes, const fs::path& baseFolder, const GlbReadOptions& options)
{
    return readBytes(bytes, baseFolder, options, "Building");
}

namespace {

// Reads a GLB file from disk.
GlbRead readFile(const fs::path& file, const GlbReadOptions& options, std::map<std::string, std::string>* made)
{
    GlbRead result;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "The file " + pathToUtf8(file) + " does not exist.");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be read.");
        return result;
    }
    in.seekg(0, std::ios::end);
    const std::streamsize size = in.tellg();
    const std::size_t length = size > 0 ? static_cast<std::size_t>(size) : 0;
    // The bytes are not cleared first, which for a big building takes as long as reading it.
    const std::unique_ptr<std::byte[]> bytes = std::make_unique_for_overwrite<std::byte[]>(length);
    if (length > 0 && !readWhole(file, bytes.get(), length)) {
        result.status = fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be read.");
        return result;
    }
    return readBytes({bytes.get(), length}, file.parent_path(), options, pathToUtf8(file.stem()), made);
}

}

GlbRead readGlb(const fs::path& file, const GlbReadOptions& options)
{
    return readFile(file, options, nullptr);
}

GlbRead glbi::readGlbNotingHashes(const fs::path& file, const GlbReadOptions& options, std::map<std::string, std::string>& made)
{
    return readFile(file, options, &made);
}

}
