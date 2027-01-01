#include "LighterGlb.h"

#include "GlbInternal.h"
#include "MeshReduce.h"

#include "plynth/core/ProjectFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace plynth::lighter {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::ordered_json;

constexpr std::uint32_t kNoPoint = std::numeric_limits<std::uint32_t>::max();
constexpr std::size_t kSmallMesh = 500;   // triangles; a mesh below this is not worth a change
constexpr double kLeastGain = 0.95;       // a mesh that keeps more of its triangles than this stays as it was
constexpr unsigned kMostThreads = 8;
constexpr int kFloat = 5126;
constexpr int kUnsignedInt = 5125;
constexpr int kVertexTarget = 34962;
constexpr int kIndexTarget = 34963;

// A file this cannot work with.
struct Problem {
    ErrorCode code;
    std::string message;
};

// The parts of a GLB: its JSON and where its data lies in the bytes of the file.
struct Document {
    std::string bytes;
    Json json;
    const char* data = nullptr;
    std::size_t size = 0;
};

std::uint32_t read32(const std::string& bytes, std::size_t at)
{
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data() + at, sizeof value);
    return value;
}

void add32(std::string& out, std::uint32_t value)
{
    char raw[4];
    std::memcpy(raw, &value, sizeof raw);
    out.append(raw, sizeof raw);
}

// Reads and checks the file.
Document readDocument(const fs::path& file)
{
    Document doc;
    std::ifstream in(file, std::ios::binary);
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(file, ec);
    if (!in || ec) throw Problem{ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be read."};
    doc.bytes.resize(static_cast<std::size_t>(size));
    in.read(doc.bytes.data(), static_cast<std::streamsize>(size));
    if (!in) throw Problem{ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be read."};
    const auto bad = [&] { return Problem{ErrorCode::BadFile, "The file " + pathToUtf8(file) + " is not a GLB file Plynth can read."}; };
    if (doc.bytes.size() < 20 || read32(doc.bytes, 0) != 0x46546C67 || read32(doc.bytes, 4) != 2) throw bad();
    bool haveJson = false;
    for (std::size_t at = 12; at + 8 <= doc.bytes.size();) {
        const std::size_t length = read32(doc.bytes, at);
        const std::uint32_t type = read32(doc.bytes, at + 4);
        at += 8;
        if (at + length > doc.bytes.size()) throw bad();
        if (type == 0x4E4F534A && !haveJson) {
            doc.json = Json::parse(doc.bytes.data() + at, doc.bytes.data() + at + length, nullptr, false);
            haveJson = true;
        } else if (type == 0x004E4942 && !doc.data) {
            doc.data = doc.bytes.data() + at;
            doc.size = length;
        }
        at += (length + 3) & ~std::size_t(3);
    }
    if (!haveJson || !doc.json.is_object()) throw bad();
    const auto list = [&](const char* key) { return doc.json.contains(key) && doc.json[key].is_array(); };
    if (!doc.data || !list("buffers") || doc.json["buffers"].size() != 1 || doc.json["buffers"][0].contains("uri") || !list("bufferViews") ||
        !list("accessors") || !list("meshes")) {
        throw Problem{ErrorCode::InvalidValue, "The file " + pathToUtf8(file) + " does not hold its meshes in one block, so no lighter copy can be made."};
    }
    for (const Json& view : doc.json["bufferViews"]) {
        if (view.contains("extensions")) {
            throw Problem{ErrorCode::InvalidValue, "The file " + pathToUtf8(file) + " is compressed, so no lighter copy can be made."};
        }
    }
    return doc;
}

// Where the values of an accessor lie.
struct Values {
    const char* data = nullptr;
    std::size_t count = 0;
    std::size_t stride = 0;
    std::size_t element = 0; // bytes of one value with all its components
    int components = 0;
    int type = kFloat;
    bool normalized = false;
};

std::size_t bytesOf(int type)
{
    switch (type) {
    case 5120:
    case 5121: return 1;
    case 5122:
    case 5123: return 2;
    case 5125:
    case 5126: return 4;
    default: return 0;
    }
}

// Finds the values of an accessor, or nothing when it is of a kind this does not handle.
std::optional<Values> valuesOf(const Document& doc, const Json& index)
{
    const Json& accessors = doc.json["accessors"];
    if (!index.is_number_integer() || index.get<long long>() < 0 || index.get<std::size_t>() >= accessors.size()) return std::nullopt;
    const Json& a = accessors[index.get<std::size_t>()];
    if (a.contains("sparse") || !a.contains("bufferView")) return std::nullopt;
    static const std::map<std::string, int> sizes{{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
    const auto components = sizes.find(a.value("type", std::string()));
    Values v;
    v.type = a.value("componentType", 0);
    v.count = a.value("count", std::size_t(0));
    v.normalized = a.value("normalized", false);
    if (components == sizes.end() || bytesOf(v.type) == 0) return std::nullopt;
    v.components = components->second;
    v.element = bytesOf(v.type) * static_cast<std::size_t>(v.components);
    const Json& views = doc.json["bufferViews"];
    const std::size_t viewIndex = a["bufferView"].get<std::size_t>();
    if (viewIndex >= views.size()) return std::nullopt;
    const Json& view = views[viewIndex];
    v.stride = view.value("byteStride", v.element);
    if (v.stride < v.element) return std::nullopt;
    const std::size_t offset = view.value("byteOffset", std::size_t(0)) + a.value("byteOffset", std::size_t(0));
    if (v.count == 0 || offset + (v.count - 1) * v.stride + v.element > doc.size) return std::nullopt;
    v.data = doc.data + offset;
    return v;
}

// One component of a value as a number.
double component(const Values& v, std::size_t index, int which)
{
    const char* p = v.data + index * v.stride + bytesOf(v.type) * static_cast<std::size_t>(which);
    const auto get = [&](auto zero, double most) {
        std::memcpy(&zero, p, sizeof zero);
        return v.normalized ? std::max(static_cast<double>(zero) / most, -1.0) : static_cast<double>(zero);
    };
    switch (v.type) {
    case 5120: return get(std::int8_t(0), 127.0);
    case 5121: return get(std::uint8_t(0), 255.0);
    case 5122: return get(std::int16_t(0), 32767.0);
    case 5123: return get(std::uint16_t(0), 65535.0);
    case 5125: return get(std::uint32_t(0), 4294967295.0);
    default: {
        float value = 0.0f;
        std::memcpy(&value, p, sizeof value);
        return value;
    }
    }
}

// The same as a float, with minus zero as zero, so equal corners have equal bytes.
float plain(const Values& v, std::size_t index, int which, double scale = 1.0)
{
    const float value = static_cast<float>(component(v, index, which) * scale);
    return value == 0.0f ? 0.0f : value;
}

// The points several primitives share: one set of attributes.
struct Stream {
    std::map<std::string, std::size_t> attributes; // name to accessor
    std::map<std::string, Values> values;
    std::size_t points = 0;
    std::vector<std::size_t> primitives;
};

// A mesh that is reduced.
struct Job {
    std::size_t mesh = 0;
    double scale = 1.0;            // the largest size it is shown at
    std::size_t triangles = 0;
    std::vector<Stream> streams;
    std::vector<std::size_t> streamOf;                 // for each primitive
    std::vector<std::optional<Values>> indices;        // for each primitive, none when it lists no indices
    std::vector<std::vector<std::uint32_t>> result;    // for each primitive, triangles over the points of its stream
    std::size_t after = 0;
    double worst = 0.0;
    bool reduced = false;
};

// True for extras that hold a list with something in it.
bool holds(const Json& extras, const char* key)
{
    return extras.contains(key) && !(extras[key].is_array() && extras[key].empty());
}

// How many triangles a mesh has.
std::size_t trianglesOf(const Document& doc, const Json& mesh)
{
    std::size_t total = 0;
    if (!mesh.contains("primitives") || !mesh["primitives"].is_array()) return 0;
    for (const Json& prim : mesh["primitives"]) {
        const int mode = prim.value("mode", 4);
        const Json attributes = prim.value("attributes", Json::object());
        const Json from = prim.contains("indices") ? prim["indices"] : attributes.value("POSITION", Json());
        if (!from.is_number_integer() || from.get<long long>() < 0 || from.get<std::size_t>() >= doc.json["accessors"].size()) continue;
        const std::size_t count = doc.json["accessors"][from.get<std::size_t>()].value("count", std::size_t(0));
        if (mode == 4) total += count / 3;
        else if ((mode == 5 || mode == 6) && count > 2) total += count - 2;
    }
    return total;
}

// Prepares a mesh, or gives nothing when it has to stay as it is.
std::optional<Job> prepare(const Document& doc, std::size_t index, double scale)
{
    const Json& mesh = doc.json["meshes"][index];
    Job job;
    job.mesh = index;
    job.scale = scale;
    job.triangles = trianglesOf(doc, mesh);
    if (job.triangles < kSmallMesh || !(scale > 0.0) || !std::isfinite(scale) || mesh.contains("weights")) return std::nullopt;
    if (mesh.contains("extras") && mesh["extras"].is_object()) {
        const Json& x = mesh["extras"];
        if (holds(x, "plynth_lods") || x.contains("plynth_lod_of") || x.contains("plynth_hull_of")) return std::nullopt;
    }
    for (const Json& prim : mesh["primitives"]) {
        if (prim.value("mode", 4) != 4 || prim.contains("targets") || !prim.contains("attributes") || !prim["attributes"].is_object()) return std::nullopt;
        if (prim.contains("extensions")) {
            for (const auto& [name, value] : prim["extensions"].items()) {
                if (name != "KHR_materials_variants") return std::nullopt;
            }
        }
        std::map<std::string, std::size_t> attributes;
        std::map<std::string, Values> values;
        std::size_t points = 0;
        for (const auto& [name, accessor] : prim["attributes"].items()) {
            const std::optional<Values> v = valuesOf(doc, accessor);
            if (!v || name.rfind("JOINTS", 0) == 0 || name.rfind("WEIGHTS", 0) == 0) return std::nullopt;
            if (points != 0 && v->count != points) return std::nullopt;
            points = v->count;
            if ((name == "POSITION" || name == "NORMAL") && (v->type != kFloat || v->components != 3)) return std::nullopt;
            if (name == "TANGENT" && v->components != 4) return std::nullopt;
            if (name.rfind("TEXCOORD_", 0) == 0 && v->components != 2) return std::nullopt;
            attributes[name] = accessor.get<std::size_t>();
            values[name] = *v;
        }
        if (attributes.count("POSITION") == 0 || attributes.count("NORMAL") == 0) return std::nullopt;
        std::optional<Values> indices;
        if (prim.contains("indices")) {
            indices = valuesOf(doc, prim["indices"]);
            if (!indices || indices->components != 1 || indices->type == kFloat) return std::nullopt;
        }
        if ((indices ? indices->count : points) % 3 != 0) return std::nullopt;
        std::size_t stream = 0;
        while (stream < job.streams.size() && job.streams[stream].attributes != attributes) ++stream;
        if (stream == job.streams.size()) job.streams.push_back(Stream{std::move(attributes), std::move(values), points, {}});
        job.streams[stream].primitives.push_back(job.streamOf.size());
        job.streamOf.push_back(stream);
        job.indices.push_back(indices);
    }
    return job;
}

// Reduces one mesh. All its surfaces go in together, so no crack opens between two materials.
bool runJob(Job& job, const meshreduce::Limits& limits, unsigned threads, const std::function<void(double)>& progress, const std::stop_token& stop)
{
    std::set<std::string> uvNames;
    std::set<std::string> colourNames;
    bool tangents = false;
    for (const Stream& stream : job.streams) {
        for (const auto& [name, values] : stream.values) {
            if (name == "TANGENT") tangents = true;
            else if (name.rfind("TEXCOORD_", 0) == 0) uvNames.insert(name);
            else if (name != "POSITION" && name != "NORMAL") colourNames.insert(name);
        }
    }

    meshreduce::Input input;
    input.uvs.resize(uvNames.size());
    input.colours.resize(colourNames.size());
    std::vector<std::uint32_t> pointIn; // for each point of the input, its point in the stream
    std::vector<std::size_t> before(job.streamOf.size(), 0);
    for (std::size_t p = 0; p < job.streamOf.size(); ++p) {
        const Stream& stream = job.streams[job.streamOf[p]];
        const std::size_t count = job.indices[p] ? job.indices[p]->count : stream.points;
        before[p] = count;
        std::vector<std::uint32_t> local(stream.points, kNoPoint);
        const auto indexAt = [&](std::size_t i) { return job.indices[p] ? static_cast<std::size_t>(component(*job.indices[p], i, 0)) : i; };
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t index = indexAt(i);
            if (index >= stream.points) return true;
            local[index] = 0;
        }
        const Values& position = stream.values.at("POSITION");
        const Values& normal = stream.values.at("NORMAL");
        for (std::size_t i = 0; i < stream.points; ++i) {
            if (local[i] == kNoPoint) continue;
            local[i] = static_cast<std::uint32_t>(pointIn.size());
            pointIn.push_back(static_cast<std::uint32_t>(i));
            input.parts.push_back(static_cast<std::uint32_t>(p));
            input.positions.push_back({plain(position, i, 0, job.scale), plain(position, i, 1, job.scale), plain(position, i, 2, job.scale)});
            input.normals.push_back({plain(normal, i, 0), plain(normal, i, 1), plain(normal, i, 2)});
            if (tangents) {
                const auto t = stream.values.find("TANGENT");
                input.tangents.push_back(t == stream.values.end() ? Float4{}
                                                                  : Float4{plain(t->second, i, 0), plain(t->second, i, 1), plain(t->second, i, 2), plain(t->second, i, 3)});
            }
            std::size_t set = 0;
            for (const std::string& name : uvNames) {
                const auto uv = stream.values.find(name);
                input.uvs[set++].push_back(uv == stream.values.end() ? Float2{} : Float2{plain(uv->second, i, 0), plain(uv->second, i, 1)});
            }
            std::size_t layer = 0;
            for (const std::string& name : colourNames) {
                std::array<float, 4> c{};
                if (const auto colour = stream.values.find(name); colour != stream.values.end()) {
                    for (int k = 0; k < colour->second.components; ++k) c[static_cast<std::size_t>(k)] = plain(colour->second, i, k);
                }
                input.colours[layer++].push_back({c[0], c[1], c[2], c[3]});
            }
        }
        for (std::size_t i = 0; i < count; ++i) input.indices.push_back(local[indexAt(i)]);
    }

    const meshreduce::Output output = meshreduce::reduce(input, limits, threads, progress, stop);
    if (output.stopped) return false;
    if (!output.reduced || output.folds > output.sourceFolds ||
        static_cast<double>(output.indices.size()) > kLeastGain * static_cast<double>(input.indices.size())) {
        return true;
    }
    job.result.assign(job.streamOf.size(), {});
    for (const std::uint32_t index : output.indices) job.result[input.parts[index]].push_back(pointIn[index]);
    for (std::size_t p = 0; p < job.result.size(); ++p) {
        if (job.result[p].empty() && before[p] > 0) return true;
    }
    job.after = output.indices.size() / 3;
    job.worst = output.worst;
    job.reduced = true;
    return true;
}

// The largest size each mesh is shown at and how many nodes show it.
struct Shown {
    std::vector<double> scale;
    std::vector<std::size_t> times;
};

Shown shownMeshes(const Json& json)
{
    Shown out;
    out.scale.assign(json["meshes"].size(), 0.0);
    out.times.assign(json["meshes"].size(), 0);
    if (!json.contains("nodes") || !json["nodes"].is_array()) return out;
    const Json& nodes = json["nodes"];
    const auto numbers = [](const Json& node, const char* key, auto& values) {
        if (!node.contains(key) || !node[key].is_array() || node[key].size() != values.size()) return;
        for (std::size_t i = 0; i < values.size(); ++i) values[i] = node[key][i].template get<double>();
    };
    std::vector<char> isChild(nodes.size(), 0);
    for (const Json& node : nodes) {
        if (!node.contains("children")) continue;
        for (const Json& child : node["children"]) {
            if (child.get<std::size_t>() < isChild.size()) isChild[child.get<std::size_t>()] = 1;
        }
    }
    std::vector<char> open(nodes.size(), 0);
    const std::function<void(std::size_t, const NativeMatrix&)> visit = [&](std::size_t index, const NativeMatrix& parent) {
        if (index >= nodes.size() || open[index]) return;
        open[index] = 1;
        const Json& node = nodes[index];
        NativeMatrix local = kNativeIdentity;
        if (node.contains("matrix")) {
            numbers(node, "matrix", local);
        } else {
            std::array<double, 3> t{0, 0, 0};
            std::array<double, 4> q{0, 0, 0, 1};
            std::array<double, 3> s{1, 1, 1};
            numbers(node, "translation", t);
            numbers(node, "rotation", q);
            numbers(node, "scale", s);
            local = glbi::matrixFromTrs(t, q, s);
        }
        const NativeMatrix world = glbi::multiply(parent, local);
        if (node.contains("mesh") && node["mesh"].get<std::size_t>() < out.times.size()) {
            const std::size_t mesh = node["mesh"].get<std::size_t>();
            ++out.times[mesh];
            for (std::size_t c = 0; c < 3; ++c) {
                out.scale[mesh] = std::max(out.scale[mesh], std::hypot(world[c * 4], world[c * 4 + 1], world[c * 4 + 2]));
            }
            // Copies placed by this extension have sizes of their own, so the mesh is left alone.
            if (node.contains("extensions") && node["extensions"].contains("EXT_mesh_gpu_instancing")) out.scale[mesh] = std::numeric_limits<double>::infinity();
        }
        if (node.contains("children")) {
            for (const Json& child : node["children"]) visit(child.get<std::size_t>(), world);
        }
        open[index] = 0;
    };
    if (json.contains("scenes") && json["scenes"].is_array() && !json["scenes"].empty()) {
        const std::size_t scene = std::min<std::size_t>(json.value("scene", std::size_t(0)), json["scenes"].size() - 1);
        if (json["scenes"][scene].contains("nodes")) {
            for (const Json& root : json["scenes"][scene]["nodes"]) visit(root.get<std::size_t>(), kNativeIdentity);
        }
    } else {
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            if (!isChild[i]) visit(i, kNativeIdentity);
        }
    }
    return out;
}

// Runs the jobs on several threads, the largest first. Each result depends on its own mesh only. False when it was stopped.
bool runJobs(std::vector<Job>& jobs, const LighterSettings& settings, const std::function<void(double)>& progress, const std::stop_token& stop)
{
    if (jobs.empty()) return true;
    meshreduce::Limits limits;
    limits.distance = settings.distanceMm / 1000.0;
    limits.normalDegrees = settings.normalDegrees;
    limits.uvShift = settings.uvShiftMm / 1000.0;
    std::vector<std::size_t> order(jobs.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return jobs[a].triangles > jobs[b].triangles; });
    const unsigned most = std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads);
    const unsigned workers = static_cast<unsigned>(std::min<std::size_t>(most, jobs.size()));
    const unsigned threadsEach = most / workers;

    double total = 0.0;
    for (const Job& job : jobs) total += static_cast<double>(job.triangles);
    std::mutex mutex;
    std::vector<double> parts(jobs.size(), 0.0);
    double told = 0.0;
    const auto report = [&](std::size_t job, double part) {
        if (!progress) return;
        const std::lock_guard<std::mutex> lock(mutex);
        parts[job] = std::max(parts[job], part);
        double sum = 0.0;
        for (std::size_t i = 0; i < jobs.size(); ++i) sum += parts[i] * static_cast<double>(jobs[i].triangles);
        if (sum / total < told + 0.002) return;
        told = sum / total;
        progress(std::min(told, 1.0));
    };

    std::atomic<std::size_t> next{0};
    std::atomic<bool> stopped{false};
    std::vector<std::exception_ptr> problems(workers);
    const auto work = [&](std::size_t worker) {
        try {
            for (std::size_t at = next.fetch_add(1); at < order.size() && !stopped; at = next.fetch_add(1)) {
                const std::size_t job = order[at];
                if (!runJob(jobs[job], limits, threadsEach, [&](double part) { report(job, part); }, stop)) stopped = true;
                report(job, 1.0);
            }
        } catch (...) {
            problems[worker] = std::current_exception();
            stopped = true;
        }
    };
    {
        std::vector<std::jthread> helpers;
        for (std::size_t i = 1; i < workers; ++i) helpers.emplace_back(work, i);
        work(0);
    }
    for (const std::exception_ptr& problem : problems) {
        if (problem) std::rethrow_exception(problem);
    }
    return !stopped && !stop.stop_requested();
}

// How often each accessor is used in the whole file.
std::vector<std::size_t> accessorUses(const Json& json)
{
    std::vector<std::size_t> uses(json["accessors"].size(), 0);
    const auto use = [&](const Json& index) {
        if (index.is_number_integer() && index.get<long long>() >= 0 && index.get<std::size_t>() < uses.size()) ++uses[index.get<std::size_t>()];
    };
    const auto useAll = [&](const Json& object) {
        for (const auto& [name, index] : object.items()) use(index);
    };
    for (const Json& mesh : json["meshes"]) {
        for (const Json& prim : mesh.value("primitives", Json::array())) {
            if (prim.contains("indices")) use(prim["indices"]);
            if (prim.contains("attributes")) useAll(prim["attributes"]);
            for (const Json& target : prim.value("targets", Json::array())) useAll(target);
        }
        const Json x = mesh.value("extras", Json::object());
        if (!x.is_object()) continue;
        for (const Json& hull : x.value("plynth_hulls", Json::array())) use(hull);
        for (const Json& lod : x.value("plynth_lods", Json::array())) {
            if (lod.contains("indices")) use(lod["indices"]);
        }
    }
    for (const Json& skin : json.value("skins", Json::array())) {
        if (skin.contains("inverseBindMatrices")) use(skin["inverseBindMatrices"]);
    }
    for (const Json& animation : json.value("animations", Json::array())) {
        for (const Json& sampler : animation.value("samplers", Json::array())) {
            if (sampler.contains("input")) use(sampler["input"]);
            if (sampler.contains("output")) use(sampler["output"]);
        }
    }
    for (const Json& node : json.value("nodes", Json::array())) {
        const Json instancing = node.value("extensions", Json::object()).value("EXT_mesh_gpu_instancing", Json::object());
        if (instancing.contains("attributes")) useAll(instancing["attributes"]);
    }
    return uses;
}

// Data that replaces what an accessor showed.
struct Fresh {
    std::size_t accessor = 0;
    std::string data;
    std::size_t stride = 0; // 0 for indices
};

// Calls change for every "bufferView" number in the file, leaving what programs stored for themselves alone.
void eachView(Json& json, const std::function<void(Json&)>& change)
{
    if (json.is_array()) {
        for (Json& item : json) eachView(item, change);
        return;
    }
    if (!json.is_object()) return;
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (it.key() == "extras") continue;
        if (it.key() == "bufferView" && it.value().is_number_integer()) change(it.value());
        else eachView(it.value(), change);
    }
}

// Gives the file back with the reduced meshes in place of the old ones. The data nothing uses any more is left out.
std::string assemble(Document& doc, const std::vector<Job>& jobs)
{
    Json& json = doc.json;
    std::vector<std::size_t> uses = accessorUses(json);
    std::vector<Fresh> fresh;
    // The accessor to write to: the old one when this was its last use, otherwise a copy of it.
    const auto target = [&](std::size_t old, std::size_t times) {
        uses[old] -= std::min(uses[old], times);
        Json entry = json["accessors"][old];
        for (const char* key : {"bufferView", "byteOffset", "min", "max"}) entry.erase(std::string(key));
        if (uses[old] == 0) {
            json["accessors"][old] = std::move(entry);
            return old;
        }
        json["accessors"].push_back(std::move(entry));
        return json["accessors"].size() - 1;
    };
    for (const Job& job : jobs) {
        if (!job.reduced) continue;
        Json& mesh = json["meshes"][job.mesh];
        for (const Stream& stream : job.streams) {
            std::vector<std::uint32_t> number(stream.points, kNoPoint);
            for (const std::size_t p : stream.primitives) {
                for (const std::uint32_t index : job.result[p]) number[index] = 0;
            }
            std::uint32_t count = 0;
            for (std::uint32_t& n : number) {
                if (n != kNoPoint) n = count++;
            }
            // Two names may show the same accessor.
            std::map<std::size_t, std::size_t> names;
            for (const auto& [name, accessor] : stream.attributes) ++names[accessor];
            std::map<std::size_t, std::size_t> moved;
            for (const auto& [name, accessor] : stream.attributes) {
                if (moved.count(accessor) != 0) continue;
                const Values& v = stream.values.at(name);
                Fresh data;
                data.stride = (v.element + 3) & ~std::size_t(3);
                data.data.assign(data.stride * count, '\0');
                std::array<float, 3> lo;
                std::array<float, 3> hi;
                lo.fill(std::numeric_limits<float>::max());
                hi.fill(std::numeric_limits<float>::lowest());
                for (std::size_t i = 0; i < number.size(); ++i) {
                    if (number[i] == kNoPoint) continue;
                    std::memcpy(data.data.data() + number[i] * data.stride, v.data + i * v.stride, v.element);
                    if (name != "POSITION") continue;
                    for (int k = 0; k < 3; ++k) {
                        const float value = static_cast<float>(component(v, i, k));
                        lo[static_cast<std::size_t>(k)] = std::min(lo[static_cast<std::size_t>(k)], value);
                        hi[static_cast<std::size_t>(k)] = std::max(hi[static_cast<std::size_t>(k)], value);
                    }
                }
                data.accessor = target(accessor, names[accessor] * stream.primitives.size());
                Json& entry = json["accessors"][data.accessor];
                entry["count"] = count;
                if (name == "POSITION") {
                    entry["min"] = Json::array({lo[0], lo[1], lo[2]});
                    entry["max"] = Json::array({hi[0], hi[1], hi[2]});
                }
                moved[accessor] = data.accessor;
                fresh.push_back(std::move(data));
            }
            for (const std::size_t p : stream.primitives) {
                Json& prim = mesh["primitives"][p];
                for (const auto& [name, accessor] : stream.attributes) prim["attributes"][name] = moved.at(accessor);
                Fresh data;
                data.data.reserve(job.result[p].size() * 4);
                for (const std::uint32_t index : job.result[p]) add32(data.data, number[index]);
                if (prim.contains("indices")) {
                    data.accessor = target(prim["indices"].get<std::size_t>(), 1);
                } else {
                    json["accessors"].push_back(Json::object());
                    data.accessor = json["accessors"].size() - 1;
                }
                Json& entry = json["accessors"][data.accessor];
                entry["componentType"] = kUnsignedInt;
                entry["count"] = job.result[p].size();
                entry["type"] = "SCALAR";
                prim["indices"] = data.accessor;
                fresh.push_back(std::move(data));
            }
        }
        if (mesh.contains("extras") && mesh["extras"].is_object()) mesh["extras"].erase(std::string("plynth_hash"));
    }

    const Json oldViews = std::move(json["bufferViews"]);
    json["bufferViews"] = Json::array();
    std::vector<char> wanted(oldViews.size(), 0);
    eachView(json, [&](Json& view) {
        if (view.get<std::size_t>() < wanted.size()) wanted[view.get<std::size_t>()] = 1;
    });
    std::string data;
    const auto pad = [&] { data.append((4 - data.size() % 4) % 4, '\0'); };
    std::vector<std::size_t> newView(oldViews.size(), 0);
    Json views = Json::array();
    for (std::size_t i = 0; i < oldViews.size(); ++i) {
        if (!wanted[i]) continue;
        Json view = oldViews[i];
        const std::size_t offset = view.value("byteOffset", std::size_t(0));
        const std::size_t length = view.value("byteLength", std::size_t(0));
        if (offset + length > doc.size) throw Problem{ErrorCode::BadFile, "A part of asset.glb reaches past the end of the file."};
        pad();
        view["byteOffset"] = data.size();
        data.append(doc.data + offset, length);
        newView[i] = views.size();
        views.push_back(std::move(view));
    }
    eachView(json, [&](Json& view) {
        if (view.get<std::size_t>() < newView.size()) view = newView[view.get<std::size_t>()];
    });
    for (Fresh& part : fresh) {
        pad();
        Json view{{"buffer", 0}, {"byteOffset", data.size()}, {"byteLength", part.data.size()}};
        if (part.stride != 0) view["byteStride"] = part.stride;
        view["target"] = part.stride != 0 ? kVertexTarget : kIndexTarget;
        json["accessors"][part.accessor]["bufferView"] = views.size();
        views.push_back(std::move(view));
        data += part.data;
        part.data = std::string();
    }
    pad();
    json["bufferViews"] = std::move(views);
    json["buffers"][0]["byteLength"] = data.size();

    std::string text = json.dump(-1, ' ', false, Json::error_handler_t::replace);
    text.append((4 - text.size() % 4) % 4, ' ');
    const std::size_t whole = 12 + 8 + text.size() + 8 + data.size();
    if (whole > std::numeric_limits<std::uint32_t>::max()) throw Problem{ErrorCode::InvalidValue, "The lighter copy would be too large for one GLB file."};
    std::string out;
    out.reserve(whole);
    add32(out, 0x46546C67);
    add32(out, 2);
    add32(out, static_cast<std::uint32_t>(whole));
    add32(out, static_cast<std::uint32_t>(text.size()));
    add32(out, 0x4E4F534A);
    out += text;
    add32(out, static_cast<std::uint32_t>(data.size()));
    add32(out, 0x004E4942);
    out += data;
    return out;
}

}

LighterGlb lightenGlb(const fs::path& file, const LighterSettings& settings, const std::function<void(double)>& progress, const std::stop_token& stop)
{
    LighterGlb out;
    const auto stopped = [&] {
        out.status = fail(ErrorCode::Cancelled, "Making the lighter copy was stopped.");
        return out;
    };
    try {
        Document doc = readDocument(file);
        if (stop.stop_requested()) return stopped();
        const Shown shown = shownMeshes(doc.json);
        std::vector<Job> jobs;
        for (std::size_t i = 0; i < shown.times.size(); ++i) {
            const long long triangles = static_cast<long long>(trianglesOf(doc, doc.json["meshes"][i]) * shown.times[i]);
            out.originalTriangles += triangles;
            out.triangles += triangles;
            if (std::optional<Job> job = prepare(doc, i, shown.scale[i])) jobs.push_back(std::move(*job));
        }
        if (!runJobs(jobs, settings, progress, stop)) return stopped();
        bool any = false;
        for (const Job& job : jobs) {
            if (!job.reduced) continue;
            any = true;
            out.triangles -= static_cast<long long>((job.triangles - job.after) * shown.times[job.mesh]);
            out.worst = std::max(out.worst, job.worst);
        }
        if (!any) {
            out.status = fail(ErrorCode::InvalidValue, "No part of this asset can be made lighter with these settings, so no copy was made.");
            return out;
        }
        out.bytes = assemble(doc, jobs);
    } catch (const Problem& problem) {
        out.status = fail(problem.code, problem.message);
    } catch (const nlohmann::json::exception& e) {
        out.status = fail(ErrorCode::BadFile, std::string("The file is not a valid GLB: ") + e.what());
    } catch (const std::bad_alloc&) {
        out.status = fail(ErrorCode::CannotRead, "There is not enough free memory to make a lighter copy of this asset.");
    } catch (const std::exception& e) {
        out.status = fail(ErrorCode::CannotRead, std::string("The lighter copy could not be made: ") + e.what());
    }
    return out;
}

}
