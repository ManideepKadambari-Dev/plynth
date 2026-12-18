// A stand-in for blender.exe in tests. It answers --version and runs the Plynth worker protocol without
// Blender: it reads the job file after "--", acts by the mode in fake_mode.txt next to the program (or the
// FAKE_BLENDER_MODE variable), and writes a result file that follows schema/blender-result.schema.json.
// Modes: ok (default), refuse_partial (a build job with a partial part fails with partial_refused), fail, crash, hang, hang_version, bad_result, no_thumbnail, no_fbx, build_problem,
// several_materials (a cleanup_material job on a .blend with no material named fails with that error),
// no_library_fail (build_complete and materials fail only for the no library and neutral look reasons),
// no_library_mixed (the same, with one more real error in build_complete),
// quality_fail (an export job reports a failing naming check with a finding on w1), quality_warn (a warning),
// quality_error (the naming check broke while it ran: status error, which never blocks),
// empty_group (the last group of an export job gets no object, so it has no file),
// light_strip (a build job lists a Light_Strip material with its emission in materials.json),
// unreadable (a probe job fails with preferences_unreadable),
// reuse (an export job gives each file and its picture a hash and marks the ones its "reuse" record lists with the same hash as reused).
// Several modes can be joined with "+", for example write_user+crash. write_user writes marker files into the
// folders BLENDER_USER_CONFIG and BLENDER_USER_EXTENSIONS name, else into config and extensions under
// FAKE_BLENDER_USER_ROOT, and into no folder when neither is set. It never uses a real default folder.
// Its records (the logs below, fake_args.txt, fake_result.json, fake_child.pid) go to the folder that
// FAKE_BLENDER_RECORDS names, else next to the program. The mode and version files are always read next to it.
// Every start also appends its arguments to fake_args.log.
// Every start also appends the BLENDER_USER_* variables it sees to fake_env.log.
// Every job is also appended as one line to fake_jobs.log next to the program.
// Every start also appends its integrity level and fetch variables to fake_starts.log (store_fetch_env.cpp).
// With FAKE_LEAVE_CHILD set, every job start leaves a sleeping child and writes its id to fake_child.pid.
// Every job also appends one JSON line to fake_extensions.log: {"task", "marker", "user_default"}. marker says
// whether the folder BLENDER_USER_EXTENSIONS names holds .plynth-prepared, user_default lists the sorted names
// in that folder's user_default. Without the variable no folder is looked at.
// A cleanup_asset job whose source file has a <file>.source_info.json beside it reports that JSON as source_info.
// The version comes from fake_version.txt next to the program, else 5.2.0.
// Probe add-ons come from FAKE_BLENDER_ADDONS (comma separated modules) and FAKE_BLENDER_BLENDERKIT
// (none, installed, enabled or signed_in).
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <crtdbg.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

int runFakeStoreFetch(const Json& job, const std::string& jobPath, const std::vector<std::string>& args);
fs::path recordFolder();
int lingerChild(const std::wstring& lockFile);
void noteStart();
void leaveChildIfAsked();

namespace {

// The folder that holds this program.
fs::path programFolder()
{
    wchar_t buffer[MAX_PATH];
    const DWORD got = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    return got > 0 ? fs::path(buffer).parent_path() : fs::path();
}

// The text of a small file with spaces at both ends removed. Empty when it is missing.
std::string readSmallFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::ostringstream text;
    text << in.rdbuf();
    std::string s = text.str();
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\n' || s[start] == '\r')) ++start;
    return s.substr(start);
}

// An environment variable as UTF-8, empty when it is not set.
std::string environment(const char* name)
{
    const std::wstring wideName(name, name + std::strlen(name));
    const DWORD size = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(wideName.c_str(), value.data(), size));
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(bytes > 0 ? bytes - 1 : 0), '\0');
    if (bytes > 1) WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, out.data(), bytes, nullptr, nullptr);
    return out;
}

// The version this fake pretends to be.
std::string fakeVersion()
{
    const std::string v = readSmallFile(programFolder() / "fake_version.txt");
    return v.empty() ? "5.2.0" : v;
}

// The modes as written, joined with "+".
std::string fakeModeText()
{
    const std::string m = readSmallFile(programFolder() / "fake_mode.txt");
    if (!m.empty()) return m;
    return environment("FAKE_BLENDER_MODE");
}

// True when write_user is one of the modes.
bool writesUser()
{
    std::stringstream list(fakeModeText());
    for (std::string part; std::getline(list, part, '+');) {
        if (part == "write_user") return true;
    }
    return false;
}

// What the fake does with a job: the first mode that is not write_user.
std::string fakeMode()
{
    std::stringstream list(fakeModeText());
    for (std::string part; std::getline(list, part, '+');) {
        if (!part.empty() && part != "write_user") return part;
    }
    return "ok";
}

// Waits until the program is killed.
[[noreturn]] void hangForever()
{
    for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

// The checksum PNG uses for each chunk.
std::uint32_t crc32(const std::string& data)
{
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const unsigned char c : data) {
        crc ^= c;
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// Four bytes, most significant first.
void put32(std::string& out, std::uint32_t v)
{
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<char>((v >> shift) & 0xFF));
}

// One PNG chunk.
void chunk(std::string& png, const char* type, const std::string& data)
{
    put32(png, static_cast<std::uint32_t>(data.size()));
    const std::string body = std::string(type) + data;
    png += body;
    put32(png, crc32(body));
}

// A valid 8 by 8 RGB PNG with a dark fill.
std::string tinyPng()
{
    std::string raw;
    for (int y = 0; y < 8; ++y) {
        raw.push_back('\0');
        for (int x = 0; x < 8; ++x) {
            raw.push_back(static_cast<char>(14 + x * 8));
            raw.push_back(static_cast<char>(17 + y * 8));
            raw.push_back(static_cast<char>(22));
        }
    }
    std::uint32_t a = 1, b = 0;
    for (const unsigned char c : raw) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    std::string z = "\x78\x01";
    z.push_back('\x01');
    z.push_back(static_cast<char>(raw.size() & 0xFF));
    z.push_back(static_cast<char>(raw.size() >> 8));
    z.push_back(static_cast<char>(~raw.size() & 0xFF));
    z.push_back(static_cast<char>((~raw.size() >> 8) & 0xFF));
    z += raw;
    put32(z, (b << 16) | a);

    std::string png = "\x89PNG\r\n\x1a\n";
    std::string header;
    put32(header, 8);
    put32(header, 8);
    header += std::string("\x08\x02\x00\x00\x00", 5);
    chunk(png, "IHDR", header);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", "");
    return png;
}

// Writes bytes to a file, making its folder.
// The bytes of a GLB with one triangle in one node, enough for the core's reader.
std::string tinyGlb()
{
    std::string bin;
    const auto addFloats = [&](const float (&values)[9]) { bin.append(reinterpret_cast<const char*>(values), sizeof(values)); };
    addFloats({0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
    addFloats({0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});
    const std::uint16_t indices[4] = {0, 1, 2, 0};
    bin.append(reinterpret_cast<const char*>(indices), sizeof(indices));
    const std::string text =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"fake_part","mesh":0}],)"
        R"("meshes":[{"name":"fake_part","primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":72,"byteLength":6}],"buffers":[{"byteLength":80}]})";
    std::string json = text;
    while (json.size() % 4 != 0) json.push_back(' ');
    const std::uint32_t total = static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + bin.size());
    const auto put = [](std::string& out, std::uint32_t value) { out.append(reinterpret_cast<const char*>(&value), 4); };
    std::string glb;
    put(glb, 0x46546C67u);
    put(glb, 2u);
    put(glb, total);
    put(glb, static_cast<std::uint32_t>(json.size()));
    put(glb, 0x4E4F534Au);
    glb += json;
    put(glb, static_cast<std::uint32_t>(bin.size()));
    put(glb, 0x004E4942u);
    glb += bin;
    return glb;
}

void writeFile(const fs::path& file, const std::string& bytes)
{
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
}

// A path from UTF-8 text.
fs::path pathFrom(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

// Writes a marker file into the user's config and extensions folders, as a Blender that loads the user's
// settings would. The folders come from the environment, else from FAKE_BLENDER_USER_ROOT, never from a
// real default.
void writeUserMarkers()
{
    const std::string root = environment("FAKE_BLENDER_USER_ROOT");
    for (const char* kind : {"config", "extensions"}) {
        const std::string name = std::string("BLENDER_USER_") + (std::string(kind) == "config" ? "CONFIG" : "EXTENSIONS");
        const std::string given = environment(name.c_str());
        fs::path folder;
        if (!given.empty()) folder = pathFrom(given);
        else if (!root.empty()) folder = pathFrom(root) / kind;
        if (folder.empty()) continue;
        writeFile(folder / "fake_marker.txt", "touched by the fake\n");
    }
}

// What the extensions folder given to this job holds. Reads no file and writes nothing there.
Json extensionsSeen(const std::string& task)
{
    bool marker = false;
    std::vector<std::string> names;
    const std::string given = environment("BLENDER_USER_EXTENSIONS");
    if (!given.empty()) {
        const fs::path folder = pathFrom(given);
        std::error_code ec;
        marker = fs::is_regular_file(folder / ".plynth-prepared", ec);
        ec.clear();
        for (fs::directory_iterator it(folder / "user_default", ec), end; !ec && it != end; it.increment(ec)) {
            const std::u8string name = it->path().filename().u8string();
            names.emplace_back(name.begin(), name.end());
        }
        std::sort(names.begin(), names.end());
    }
    return Json{{"task", task}, {"marker", marker}, {"user_default", names}};
}

// Prints a progress line the way the worker does.
void progress(const char* step, int index, int count, const char* message)
{
    Json p = Json{{"progress", Json{{"step", step}, {"index", index}, {"count", count}, {"message", message}}}};
    std::cout << "PLYNTH:" << p.dump() << std::endl;
}

// Writes the result through a temporary file and a rename.
void writeResult(const fs::path& file, const Json& result)
{
    fs::path tmp = file;
    tmp += ".tmp";
    writeFile(tmp, result.dump(2));
    std::error_code ec;
    fs::rename(tmp, file, ec);
}

// The size, counts and lists every successful asset result has.
Json measures(bool measured)
{
    if (!measured) return Json{{"size", nullptr}, {"triangles", nullptr}, {"objects", nullptr}, {"materials", nullptr}, {"textures", nullptr}};
    return Json{{"size", Json{{"width", 0.5}, {"depth", 0.5}, {"height", 0.9}}},
                {"triangles", 12},
                {"objects", 1},
                {"materials", Json::array({"Fake"})},
                {"textures", Json::array()}};
}

// The probe output from the environment variables.
Json probeOutput(const std::string& version)
{
    Json addons = Json::array();
    std::vector<std::string> modules;
    std::stringstream list(environment("FAKE_BLENDER_ADDONS"));
    for (std::string m; std::getline(list, m, ',');) {
        if (!m.empty()) modules.push_back(m);
    }
    const std::string kit = environment("FAKE_BLENDER_BLENDERKIT");
    const bool installed = kit == "installed" || kit == "enabled" || kit == "signed_in";
    const bool enabled = kit == "enabled" || kit == "signed_in";
    if (enabled) modules.push_back("bl_ext.user_default.blenderkit");
    for (const std::string& m : modules) addons.push_back(Json{{"module", m}, {"name", m}, {"version", "1.0.0"}});
    return Json{{"blender", Json{{"version", version}, {"version_text", version + " LTS"}, {"python", "3.11.9"}, {"build_date", "2026-07-14"}}},
                {"addons", addons},
                {"blenderkit", Json{{"installed", installed}, {"enabled", enabled}, {"signed_in", kit == "signed_in"}}}};
}


// The material.json of a source folder, or null when there is none.
Json readMaterialSource(const fs::path& folder)
{
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return nullptr;
    std::ifstream in(folder / "material.json", std::ios::binary);
    if (!in) return nullptr;
    const Json json = Json::parse(in, nullptr, false);
    return json.is_object() ? json : Json(nullptr);
}

// The cleanup_material task: four map files (opacity when the job gives a value below 1), thumb.png and the
// fields of material.json that the worker would report.
Json materialOutput(const Json& params, const std::string& mode)
{
    const fs::path folder = pathFrom(params["output_folder"].get<std::string>());
    const Json& source = params["source"];
    const bool wantThumbnail = params["thumbnail"]["render"].get<bool>();

    Json maps = Json::object();
    for (const char* channel : {"base_color", "normal", "roughness", "metallic"}) {
        writeFile(folder / "textures" / (std::string(channel) + ".png"), tinyPng());
        maps[channel] = Json{{"file", std::string("textures/") + channel + ".png"}, {"from", "file"}, {"detail", "fake.png"}};
    }
    const Json& values = source["values"];
    const bool opacity = values.contains("opacity") && values["opacity"].get<double>() < 1.0;
    if (opacity) writeFile(folder / "textures" / "opacity.png", tinyPng());
    maps["opacity"] = opacity ? Json{{"file", "textures/opacity.png"}, {"from", "value"}, {"detail", std::to_string(values["opacity"].get<double>())}}
                              : Json{{"file", nullptr}, {"from", "none"}, {"detail", ""}};
    maps["occlusion"] = Json{{"file", nullptr}, {"from", "none"}, {"detail", ""}};
    bool exactLost = false;
    if (source.contains("maps") && source["maps"].is_object()) {
        for (const char* channel : {"emission", "height", "specular", "transmission", "coat"}) {
            if (!source["maps"].contains(channel)) continue;
            writeFile(folder / "textures" / (std::string(channel) + ".png"), tinyPng());
            maps[channel] = Json{{"file", std::string("textures/") + channel + ".png"}, {"from", "file"}, {"detail", "fake.png"}};
            if (std::string(channel) == "emission") exactLost = true;
        }
    }

    const Json sourceFile = source["kind"] == "texture_set" ? readMaterialSource(pathFrom(source["path"].get<std::string>())) : Json(nullptr);
    Json info = nullptr;
    if (sourceFile.is_object()) {
        info = Json::object();
        for (const char* key : {"id", "name", "groups", "tags", "license", "class"}) {
            if (sourceFile.contains(key)) info[key] = sourceFile[key];
        }
    }
    Json tile = Json{{"width", 1.0}, {"height", 1.0}};
    if (params["tile_size"].is_object()) tile = params["tile_size"];
    else if (sourceFile.is_object() && sourceFile.contains("tile_size")) tile = sourceFile["tile_size"];

    Json thumbnail = Json{{"file", nullptr}, {"engine", nullptr}, {"error", nullptr}};
    if (wantThumbnail && mode == "no_thumbnail") {
        thumbnail["error"] = "Fake render failure";
    } else if (wantThumbnail) {
        writeFile(folder / "thumb.png", tinyPng());
        thumbnail = Json{{"file", "thumb.png"}, {"engine", "eevee"}, {"error", nullptr}};
    }
    Json picked = nullptr;
    if (source["kind"] == "blend") picked = source["material"].is_string() ? source["material"] : Json("FakeMaterial");

    Json out = Json::object();
    out["maps"] = maps;
    if (exactLost) out["not_exact"] = Json::array({"fake_note"});
    out["texture_size"] = Json{{"width", 8}, {"height", 8}};
    out["tile_size"] = tile;
    out["picked_material"] = picked;
    out["source_info"] = info;
    out["thumbnail"] = thumbnail;
    return out;
}

// The steps the fake build reports.
constexpr const char* kBuildSteps[] = {"prepare_scene", "walls", "openings", "floors", "assets", "materials", "save_blend", "export_fbx"};

// The sum of one list over all floors of a build job. A floor without the list adds nothing.
int sumOf(const Json& floors, const char* key)
{
    int total = 0;
    for (const Json& floor : floors) total += floor.contains(key) ? static_cast<int>(floor[key].size()) : 0;
    return total;
}

// The materials.json the fake build writes: each library material of the job, and a neutral Wall_Outside
// when a ring edge has no material, and with glow a Light_Strip look that carries its emission. Returns how many
// materials it lists.
int writeBuiltMaterials(const fs::path& folder, const Json& params, bool glow)
{
    Json materials = Json::array();
    for (const Json& m : params["materials"]) {
        materials.push_back(Json{{"name", m["id"]},
                                 {"material", m["id"]},
                                 {"surface", nullptr},
                                 {"maps", m["maps"]},
                                 {"alpha_mode", m["maps"]["opacity"].is_null() ? "opaque" : "blend"}});
    }
    bool neutral = false;
    for (const Json& floor : params["floors"]) {
        for (const Json& solid : floor["wall_solids"]) {
            for (const Json& edge : solid["outline"]["edges"]) neutral = neutral || edge["material"].is_null();
        }
    }
    if (neutral) {
        const std::u8string utf8 = (folder / "textures" / "Wall_Outside_").generic_u8string();
        const std::string base(utf8.begin(), utf8.end());
        materials.push_back(Json{{"name", "Wall_Outside"},
                                 {"material", nullptr},
                                 {"surface", "Wall_Outside"},
                                 {"maps", Json{{"base_color", base + "base_color.png"},
                                               {"normal", base + "normal.png"},
                                               {"roughness", base + "roughness.png"},
                                               {"metallic", base + "metallic.png"},
                                               {"opacity", nullptr},
                                               {"occlusion", nullptr}}},
                                 {"alpha_mode", "opaque"}});
    }
    if (glow) {
        const std::u8string utf8 = (folder / "textures" / "Light_Strip_").generic_u8string();
        const std::string base(utf8.begin(), utf8.end());
        materials.push_back(Json{{"name", "Light_Strip"},
                                 {"material", nullptr},
                                 {"surface", nullptr},
                                 {"maps", Json{{"base_color", base + "base_color.png"},
                                               {"normal", base + "normal.png"},
                                               {"roughness", base + "roughness.png"},
                                               {"metallic", base + "metallic.png"},
                                               {"opacity", nullptr},
                                               {"occlusion", nullptr}}},
                                 {"alpha_mode", "opaque"},
                                 {"emission", Json{{"colour", Json::array({1.0, 0.8, 0.5})}, {"strength", 12.5}}}});
    }
    const int count = static_cast<int>(materials.size());
    Json slots = Json::array();
    for (const Json& m : materials) slots.push_back(m["name"]);
    const Json noAssets = Json::array();
    for (const Json& asset : params.contains("assets") ? params["assets"] : noAssets) {
        for (const Json& m : asset.contains("materials") ? asset["materials"] : noAssets) {
            materials.push_back(Json{{"name", m["name"]},
                                     {"material", nullptr},
                                     {"surface", nullptr},
                                     {"asset", asset["id"]},
                                     {"maps", m["maps"]},
                                     {"alpha_mode", m["maps"]["opacity"].is_null() ? "opaque" : "blend"}});
        }
    }
    Json objects = Json::array();
    for (const Json& floor : params["floors"]) {
        objects.push_back(Json{{"name", "SM_" + floor["id"].get<std::string>() + "_Walls"}, {"slots", slots}});
    }
    const Json file = Json{{"format", "plynth-build-materials"}, {"version", 1}, {"materials", materials}, {"objects", objects}};
    writeFile(folder / "materials.json", file.dump(2) + "\n");
    return count;
}

// The preview parts the fake build writes: one file per floor, one more for each floor with slab polygons and with roofs, and
// parts.json listing them.
void writePreviewParts(const fs::path& folder, const Json& floors)
{
    Json parts = Json::array();
    for (const Json& floor : floors) {
        const std::string id = floor["id"].get<std::string>();
        writeFile(folder / (id + ".fbx"), "FAKEFBX");
        parts.push_back(Json{{"floor", id}, {"kind", "storey"}, {"file", id + ".fbx"}});
        if (!floor["slab"]["polygons"].empty()) {
            writeFile(folder / (id + "_slab.fbx"), "FAKEFBX");
            parts.push_back(Json{{"floor", id}, {"kind", "slab"}, {"file", id + "_slab.fbx"}});
        }
        if (floor["roofs"].empty()) continue;
        writeFile(folder / (id + "_roof.fbx"), "FAKEFBX");
        parts.push_back(Json{{"floor", id}, {"kind", "roof"}, {"file", id + "_roof.fbx"}});
    }
    const Json file = Json{{"format", "plynth-build-preview"}, {"version", 1}, {"parts", parts}};
    writeFile(folder / "parts.json", file.dump(2) + "\n");
}

// What the fake build task writes and reports.
Json buildOutput(const Json& params, const std::string& mode)
{
    const fs::path folder = pathFrom(params["output_folder"].get<std::string>());
    writeFile(folder / "building.blend", "FAKEBLEND");
    const bool fbx = params["fbx_file"].is_string();
    if (fbx) writeFile(folder / "building.fbx", "FAKEFBX");
    const int materialCount = fbx ? writeBuiltMaterials(folder, params, mode == "light_strip") : static_cast<int>(params["materials"].size());

    const Json& floors = params["floors"];
    const int solids = sumOf(floors, "wall_solids");
    const int openings = sumOf(floors, "openings");
    const int rooms = sumOf(floors, "rooms");
    const int items = sumOf(floors, "items");
    const int stairs = sumOf(floors, "stairs");
    const int roofs = sumOf(floors, "roofs");
    int slabs = 0;
    for (const Json& floor : floors) slabs += floor["slab"]["polygons"].empty() ? 0 : 1;
    if (fbx && params["preview_folder"].is_string()) writePreviewParts(folder / params["preview_folder"].get<std::string>(), floors);
    const int generated = sumOf(floors, "generator_items");
    int collision = items + generated;
    for (const Json& floor : floors) {
        if (!floor.contains("collision")) continue;
        for (const Json& shape : floor["collision"]) collision += static_cast<int>(shape["pieces"].size() + (shape.contains("hulls") ? shape["hulls"].size() : 0));
    }
    int fills = 0;
    const bool fill = params["settings"]["fill_openings"].get<bool>();
    Json problems = Json::array();
    for (const Json& floor : floors) {
        for (const Json& opening : floor["openings"]) {
            if (fill && opening["type"] != "plain") ++fills;
            if (mode == "build_problem" && problems.empty()) {
                problems.push_back(Json{{"code", "cut_failed"},
                                        {"severity", "error"},
                                        {"message", "The cut for opening " + opening["id"].get<std::string>() + " failed."},
                                        {"floor", floor["id"]},
                                        {"object", opening["id"]},
                                        {"step", "openings"}});
            }
        }
    }
    const int objects = solids + openings + rooms * 2 + items + generated;
    Json steps = Json::array();
    for (const char* step : kBuildSteps) steps.push_back(Json{{"step", step}, {"ms", 3}});

    Json out = Json::object();
    out["blend_file"] = "building.blend";
    out["fbx_file"] = fbx ? Json("building.fbx") : Json(nullptr);
    out["materials_file"] = fbx ? Json("materials.json") : Json(nullptr);
    out["objects"] = objects;
    out["triangles"] = objects * 12;
    out["counts"] = Json{{"wall_solids", solids}, {"openings_cut", openings}, {"fills", fills}, {"rooms", rooms}, {"items", items},
                       {"materials", materialCount}, {"slabs", slabs}, {"stairs", stairs}, {"roofs", roofs}, {"collision", collision}};
    if (generated > 0) out["counts"]["generators"] = generated;
    out["steps"] = steps;
    out["problems"] = problems;
    return out;
}

// The steps the fake export reports.
constexpr const char* kExportSteps[] = {"open_blend", "prepare",   "name_objects", "textures",
                                        "checks",     "finish_objects", "write_fbx",    "file_checks"};

// One check result of the fake export.
Json fakeCheck(const char* id, const char* name, const char* phase, const char* status, const char* message, Json findings = Json::array())
{
    return Json{{"id", id}, {"name", name}, {"phase", phase}, {"status", status}, {"message", message}, {"findings", std::move(findings)}};
}

// What the fake export_library_many task writes and reports: an asset entry gets <mesh_name>.fbx and one mesh, a
// material entry nothing, and an entry whose id starts with "broken" fails without stopping the others.
Json libraryManyOutput(const Json& params)
{
    Json entries = Json::array();
    for (const Json& entry : params["entries"]) {
        const std::string id = entry["id"].get<std::string>();
        if (id.rfind("broken", 0) == 0) {
            entries.push_back(Json{{"id", id}, {"ok", false}, {"error", Json{{"code", "export_failed"}, {"message", "Fake export failure of " + id + "."}}}});
            continue;
        }
        Json output = Json{{"mesh_file", nullptr}, {"meshes", Json::array()}, {"texture_files", Json::array()}};
        if (entry["kind"] == "asset") {
            const std::string name = entry["mesh_name"].get<std::string>();
            writeFile(pathFrom(entry["output_folder"].get<std::string>()) / pathFrom(name + ".fbx"), "FAKEFBX");
            output["mesh_file"] = name + ".fbx";
            output["meshes"].push_back(Json{{"name", name}, {"slots", 1}, {"triangles", 12}, {"translucent", false}});
        }
        entries.push_back(Json{{"id", id}, {"ok", true}, {"output", output}});
    }
    return Json{{"entries", entries}};
}

// A 40 digit lower case hash of a mesh name and the text of fake_hash_salt.txt next to the program, so a test can
// change what the fake says a mesh holds by changing that file.
std::string fakeMeshHash(const std::string& meshName)
{
    const std::string text = meshName + "|" + readSmallFile(programFolder() / "fake_hash_salt.txt");
    std::string out;
    std::uint64_t hash = 1469598103934665603ULL;
    for (int round = 0; round < 3; ++round) {
        for (const char c : text) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        hash ^= static_cast<std::uint64_t>(round + 1);
        char piece[17];
        std::snprintf(piece, sizeof(piece), "%016llx", static_cast<unsigned long long>(hash));
        out += piece;
    }
    return out.substr(0, 40);
}

// Says whether the job's reuse record lists this name with this hash (issue 241); "section" is files or textures.
bool reuseHolds(const Json& params, const char* section, const std::string& name, const std::string& hash)
{
    if (!params.contains("reuse") || !params["reuse"].is_object() || !params["reuse"].contains(section)) return false;
    const Json& listed = params["reuse"][section];
    return listed.is_object() && listed.contains(name) && listed[name] == hash;
}

// What the fake export task writes and reports: every group's file and Textures/T_Fake_BaseColor.png when the job
// writes and no scene check fails (or it is forced).
Json exportOutput(const Json& params, const std::string& mode)
{
    const fs::path folder = pathFrom(params["output_folder"].get<std::string>());
    const bool failing = mode == "quality_fail";
    const bool warning = mode == "quality_warn";
    const bool write = params["write"].get<bool>() && (!failing || params["force"].get<bool>());

    Json files = Json::array();
    Json textures = Json::array();
    Json emptyGroups = Json::array();
    Json kitOutput = nullptr;
    Json textureFiles = Json::array();
    Json instancesOutput = nullptr;
    Json exteriorOutput = nullptr;
    Json zoneOutput = nullptr;
    const Json shaping = params.contains("shaping") ? params["shaping"] : Json::object();
    if (write) {
        const std::size_t groupCount = params["groups"].size();
        std::size_t position = 0;
        for (const Json& group : params["groups"]) {
            ++position;
            // Mode empty_group: the last group gets no object, so no file is written for it.
            if (mode == "empty_group" && position == groupCount) {
                emptyGroups.push_back(group["id"]);
                continue;
            }
            writeFile(folder / pathFrom(group["file"].get<std::string>()), "FAKEFBX");
            // One mesh per file, named the way the profile names a group mesh, one per floor when the job asks.
            std::string meshName = pathFrom(group["file"].get<std::string>()).stem().string();
            if (params["profile"] == "unreal") meshName = "SM_" + meshName;
            if (shaping.value("split_by_floor", false)) meshName += "_f1";
            Json meshEntry = Json{{"name", meshName}, {"slots", 2}, {"triangles", 144}, {"translucent", false}, {"hash", fakeMeshHash(meshName)}};
            if (shaping.value("split_interior", false)) meshEntry["zone"] = "outside";
            Json fileEntry = Json{{"group", group["id"]},
                                  {"file", group["file"]},
                                  {"objects", 12},
                                  {"triangles", 144},
                                  {"slots", 2},
                                  {"meshes", Json::array({meshEntry})}};
            // Mode reuse: the file has a hash, and one the job's reuse record lists with the same hash is "copied".
            if (mode == "reuse") {
                const std::string hash = fakeMeshHash("file|" + group["file"].get<std::string>());
                fileEntry["hash"] = hash;
                if (reuseHolds(params, "files", group["file"].get<std::string>(), hash)) fileEntry["reused"] = true;
            }
            files.push_back(std::move(fileEntry));
        }
        if (shaping.value("split_interior", false) || shaping.value("exterior_only", false)) {
            zoneOutput = Json{{"inside_faces", 40}, {"outside_faces", 104}, {"inside_triangles", 50}, {"outside_triangles", 94},
                              {"split_objects", shaping.value("split_interior", false) ? 2 : 0}, {"inside_openings", Json::array({"o2"})}};
        }
        if (shaping.value("exterior_only", false) && !params["groups"].empty()) {
            const std::string stem = pathFrom(params["groups"][0]["file"].get<std::string>()).stem().string();
            const std::string exteriorFile = stem + "_Exterior" + pathFrom(params["groups"][0]["file"].get<std::string>()).extension().string();
            const std::string exteriorData = stem + "_exterior.json";
            const std::string exteriorMesh = (params["profile"] == "unreal" ? "SM_" : "") + stem + "_Exterior";
            writeFile(folder / pathFrom(exteriorFile), "FAKEEXTERIOR");
            Json data = Json{{"format", "plynth-export-exterior"}, {"version", 1}, {"unit", "m"}, {"file", exteriorFile}, {"back_planes", 3}};
            data["meshes"] = Json::array({Json{{"name", exteriorMesh}, {"triangles", 90}, {"hash", fakeMeshHash(exteriorMesh)},
                                               {"slot_names", Json::array({"Fake_Shared", "Window_Back"})}, {"translucent", false}, {"collision", "none"}}});
            writeFile(folder / pathFrom(exteriorData), data.dump(2));
            exteriorOutput = Json{{"file", exteriorFile}, {"data", exteriorData}, {"meshes", 1}, {"triangles", 90}, {"back_planes", 3}};
        }
        if (params.contains("kit") && params["kit"].is_object()) {
            const Json& kitJob = params["kit"];
            const int pieces = static_cast<int>(kitJob["pieces"].size());
            writeFile(folder / pathFrom(kitJob["file"].get<std::string>()), "FAKEKIT");
            kitOutput = Json{{"file", kitJob["file"]}, {"pieces", pieces}, {"objects", pieces * 2}, {"triangles", 100 * pieces},
                                {"covers", kitJob.contains("covers") ? kitJob["covers"] : Json::array()}};
        }
        // A job that puts the textures inside the files (issues 183 and 184) leaves no Textures folder behind.
        if (!params.value("embed_textures", false)) {
            writeFile(folder / pathFrom(params["textures_folder"].get<std::string>()) / "T_Fake_BaseColor.png", tinyPng());
        }
        textures.push_back("T_Fake_BaseColor.png");
        Json textureEntry = Json{{"file", "T_Fake_BaseColor.png"},
                                 {"width", 2048},
                                 {"height", 2048},
                                 {"source_width", 2048},
                                 {"source_height", 2048},
                                 {"bytes", static_cast<long long>(tinyPng().size())},
                                 {"packed", Json::array()}};
        if (mode == "reuse") {
            const std::string sourceHash = fakeMeshHash("texture|T_Fake_BaseColor.png");
            textureEntry["source_hash"] = sourceHash;
            if (reuseHolds(params, "textures", "T_Fake_BaseColor.png", sourceHash)) textureEntry["reused"] = true;
        }
        textureFiles.push_back(std::move(textureEntry));
        if (shaping.value("instances", false) && shaping.contains("instances_file") && shaping["instances_file"].is_string()) {
            const std::string instancesFile = shaping["instances_file"].get<std::string>();
            writeFile(folder / pathFrom(instancesFile), "FAKEINSTANCES");
            const std::string firstGroup = params["groups"].empty() ? std::string("building") : params["groups"][0]["id"].get<std::string>();
            const Json identity = Json::array({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
            const Json moved = Json::array({1, 0, 0, 2.5, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1});
            instancesOutput = Json{{"file", instancesFile},
                                   {"objects", 2},
                                   {"triangles", 300},
                                   {"meshes", Json::array({Json{{"name", "SM_FakeChair"},
                                                                {"slots", 1},
                                                                {"triangles", 300},
                                                                {"translucent", false},
                                                                {"asset", "fake_chair"},
                                                                {"kind", "item"},
                                                                {"mirrored", false},
                                                                {"placements", Json::array({Json{{"id", "i2"}, {"group", firstGroup}, {"matrix", moved}},
                                                                                            Json{{"id", "i1"}, {"group", firstGroup}, {"matrix", identity}}})}}})}};
        }
    }

    Json naming = fakeCheck("naming", "Naming", "scene", "pass", "Every name follows the rules.");
    if (failing) {
        naming = fakeCheck("naming", "Naming", "scene", "fail", "One object has a bad name.",
                           Json::array({Json{{"object", "SM_Bad Name"}, {"plan_id", "w1"}, {"message", "The name has a space in it."}}}));
    } else if (warning) {
        naming = fakeCheck("naming", "Naming", "scene", "warning", "One name is unusual.");
    } else if (mode == "quality_error") {
        naming = fakeCheck("naming", "Naming", "scene", "error", "The check Naming broke while it ran. See blender.log.");
    }
    Json checks = Json::array();
    checks.push_back(fakeCheck("build_current", "Build is up to date", "scene", "pass", "The build matches the plan."));
    checks.push_back(naming);
    if (mode == "no_library_fail" || mode == "no_library_mixed") {
        Json complete = Json::array({Json{{"object", ""}, {"plan_id", nullptr}, {"message", "No library is set, so the furniture is left out of the build."}}});
        if (mode == "no_library_mixed") complete.push_back(Json{{"object", ""}, {"plan_id", nullptr}, {"message", "A wall could not be built."}});
        checks.push_back(fakeCheck("build_complete", "Build is complete", "scene", "fail", "The last build had errors.", complete));
        checks.push_back(fakeCheck("materials", "Materials and textures", "scene", "fail", "Some materials are not ready.",
                                   Json::array({Json{{"object", "M_Wall"}, {"plan_id", nullptr}, {"message", "The slot M_Wall has no material, so it shows the neutral plaster look."}}})));
    }
    checks.push_back(write ? fakeCheck("fbx_scale", "File scale", "file", "pass", "The files have the right size.")
                           : fakeCheck("fbx_scale", "File scale", "file", "skipped", "Nothing was written."));

    Json steps = Json::array();
    for (const char* step : kExportSteps) steps.push_back(Json{{"step", step}, {"ms", 2}});

    const int groups = static_cast<int>(files.size());
    // Every part slot of the job got a face, with its shared slot from the match or a fixed one.
    Json partSlots = Json::array();
    if (write && params.contains("part_slots")) {
        for (const Json& slot : params["part_slots"]) {
            const Json& match = slot["match"];
            partSlots.push_back(Json{{"name", slot["name"]},
                                     {"base", match.contains("slot") ? match["slot"] : Json("Fake_Shared")},
                                     {"object", slot["object"]}});
        }
    }

    // Every asset the job's materials name is one item placed once.
    Json items = Json::array();
    {
        std::set<std::string> seen;
        for (const Json& material : params["materials"]) {
            if (!material.contains("asset") || !seen.insert(material["asset"].get<std::string>()).second) continue;
            items.push_back(Json{{"name", material["asset"]}, {"kind", "asset"}, {"placed", 1}, {"instanced", false}, {"small", false}, {"triangles", 100}});
        }
    }

    Json out = Json::object();
    out["written"] = write;
    // Mode kit_only: the kit covers all the building, so no group file is left, and only the kit is written.
    if (mode == "kit_only") {
        out["written"] = false;
        files = Json::array();
    }
    out["texture_files"] = textureFiles;
    out["items"] = items;
    out["instances"] = instancesOutput;
    out["hidden_faces_removed"] = shaping.value("remove_hidden_faces", false) ? 5 : 0;
    out["hidden_triangles_removed"] = shaping.value("remove_hidden_faces", false) ? 8 : 0;
    Json sheets = Json::object();
    if (shaping.value("atlas", false)) sheets["atlas"] = Json{{"mode", "atlas"}, {"pages", Json::array()}};
    if (shaping.value("trim_sheet", false)) sheets["trim_sheet"] = Json{{"mode", "trim"}, {"pages", Json::array()}};
    if (shaping.value("bake_wear", false)) sheets["bake_wear"] = Json{{"layer", "Plynth_Shape"}, {"objects", 1}};
    if (!sheets.empty()) out["sheets"] = sheets;
    out["files"] = files;
    out["textures"] = textures;
    out["objects"] = 12 * groups;
    out["triangles"] = 144 * groups;
    out["collision_objects"] = 3 * groups;
    out["empty_groups"] = emptyGroups;
    if (!partSlots.empty()) out["part_slots"] = partSlots;
    out["kit"] = kitOutput;
    if (!exteriorOutput.is_null()) out["exterior"] = exteriorOutput;
    if (!zoneOutput.is_null()) out["interior_split"] = zoneOutput;
    out["checks"] = checks;
    out["steps"] = steps;
    // A job with lod_groups (the plain export, 0.5.4) reports the LOD groups it made.
    if (params.value("lod_groups", false) && write) {
        out["lods"] = Json{{"meshes", 2},
                           {"objects", 3},
                           {"files", Json::array()},
                           {"entries", Json::array({Json{{"mesh", "Fake_Wall"}, {"kind", "solid"}, {"triangles", Json::array({96, 48, 24})}},
                                                    Json{{"mesh", "Fake_Sofa"}, {"kind", "furniture"}, {"triangles", Json::array({48, 24})}}})},
                           {"mixed", Json::array()},
                           {"level_triangles", Json::array({144, 72, 24})}};
    }
    // Mode weight: the weight of issue 182 and the names and values the materials file takes from the cuts.
    if (mode == "weight" && write) {
        const Json before = Json{{"meshes", 14}, {"objects", 12}, {"stored_triangles", 200}, {"slots", 30}, {"textures", 6},
                                 {"texture_bytes", 9000}, {"texture_memory", 40000}};
        const Json after = Json{{"meshes", 10}, {"objects", 12}, {"stored_triangles", 144}, {"slots", 24}, {"textures", 1},
                                {"texture_bytes", static_cast<long long>(tinyPng().size())}, {"texture_memory", 64}};
        out["weight"] = Json{{"before", before}, {"after", after},
                             {"cuts", Json{{"shared_meshes", 4}, {"merged_slots", 6}, {"constant_textures", 3}, {"duplicate_textures", 2}}}};
        out["texture_names"] = Json{{"T_Fake_Roughness", "T_Fake_BaseColor.png"}};
        out["texture_values"] = Json{{"T_Fake_BaseColor.png", Json::array({0.5, 0.5, 0.5})}};
    }
    return out;
}

}

// The command line arguments as UTF-8, read from the wide command line so non ASCII paths survive.
std::vector<std::string> commandLineArguments()
{
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    for (int i = 1; i < count; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string text(static_cast<std::size_t>(size > 0 ? size - 1 : 0), '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, text.data(), size, nullptr, nullptr);
        out.push_back(text);
    }
    LocalFree(wide);
    return out;
}

// Sends failure reports of the C runtime and Windows to stderr instead of dialogs, so a failing run of this
// tool ends instead of waiting for someone to close a window.
void quietFailures()
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    for (const int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
}

// The fake's mount check: every model is stored upside down or facing away. A ceiling item has its canopy at the
// bottom, a wall item its back plate at the front, a standing one its base at the top; unknown finds nothing. With
// apply the turn is made, as the real cleanup does when it is sure; otherwise the proposed turn's picture is written
// to the preview file when one is given.
Json fakeMount(const Json& request, bool cleanup)
{
    const std::string kind = request.value("kind", "unknown");
    Json mount = Json{{"kind", kind}, {"face", nullptr}, {"confidence", 0.0}, {"turns", Json::array({0, 0, 0})},
                      {"applied", Json::array({0, 0, 0})}, {"reason", "Nothing marks a mounting face."}, {"preview_file", nullptr}};
    if (kind == "unknown") return mount;
    const std::string face = kind == "ceiling" ? "bottom" : kind == "wall" ? "front" : "top";
    const Json turns = kind == "wall" ? Json::array({0, 0, 180}) : Json::array({0, 180, 0});
    const std::string target = kind == "ceiling" ? "top" : kind == "wall" ? "back" : "bottom";
    mount["confidence"] = 0.9;
    mount["reason"] = "Fake mount check.";
    if (cleanup && request.value("apply", false)) {
        mount["face"] = target;
        mount["applied"] = turns;
        return mount;
    }
    mount["face"] = face;
    mount["turns"] = turns;
    if (request.contains("preview_file")) {
        const fs::path preview = pathFrom(request["preview_file"].get<std::string>());
        writeFile(preview, tinyPng());
        mount["preview_file"] = preview.filename().string();
    }
    return mount;
}

int main()
{
    quietFailures();
    const std::vector<std::string> args = commandLineArguments();
    if (args.size() == 2 && args[0] == "--linger") return lingerChild(pathFrom(args[1]).wstring());
    {
        std::ofstream log(recordFolder() / "fake_args.log", std::ios::binary | std::ios::app);
        for (std::size_t i = 0; i < args.size(); ++i) log << (i ? "|" : "") << args[i];
        log << "\n";
    }
    noteStart();
    if (std::find(args.begin(), args.end(), "--version") == args.end()) leaveChildIfAsked();
    if (writesUser()) writeUserMarkers();
    {
        std::ofstream log(recordFolder() / "fake_env.log", std::ios::binary | std::ios::app);
        log << (std::find(args.begin(), args.end(), "--version") != args.end() ? "version" : "job");
        for (const char* name : {"BLENDER_USER_RESOURCES", "BLENDER_USER_CONFIG", "BLENDER_USER_SCRIPTS", "BLENDER_USER_EXTENSIONS", "BLENDER_USER_DATAFILES"})
            log << "|" << name << "=" << environment(name);
        log << "\n";
    }
    const std::string mode = fakeMode();
    const std::string version = fakeVersion();

    for (const std::string& a : args) {
        if (a == "--version") {
            if (mode == "hang_version") hangForever();
            std::cout << "Blender " << version << " LTS" << std::endl;
            std::cout << "\tbuild date: 2026-07-14" << std::endl;
            return 0;
        }
    }

    std::string jobPath;
    bool afterDashes = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--") afterDashes = true;
        else if (afterDashes && args[i] == "--job" && i + 1 < args.size()) jobPath = args[i + 1];
    }
    if (jobPath.empty()) {
        std::cerr << "fake blender: no --job given" << std::endl;
        return 3;
    }
    std::ifstream in(pathFrom(jobPath), std::ios::binary);
    if (!in) {
        std::cerr << "fake blender: the job file could not be read" << std::endl;
        return 3;
    }
    const Json job = Json::parse(in, nullptr, false);
    if (job.is_discarded()) return 3;

    {
        std::ofstream log(recordFolder() / "fake_jobs.log", std::ios::binary | std::ios::app);
        log << job.dump() << "\n";
    }
    {
        std::ofstream log(recordFolder() / "fake_extensions.log", std::ios::binary | std::ios::app);
        log << extensionsSeen(job["task"].get<std::string>()).dump() << "\n";
    }

    if (job["task"] == "blenderkit_fetch") return runFakeStoreFetch(job, jobPath, args);
    if (job["task"].get<std::string>() == "probe") {
        const Json& given = job["params"];
        const Json folders = given.is_object() && given.contains("user_folders") ? given["user_folders"] : Json();
        bool complete = folders.is_object();
        for (const char* key : {"config", "scripts", "extensions", "blenderkit_data"}) {
            complete = complete && folders.contains(key) && folders[key].is_string() && !folders[key].get<std::string>().empty();
        }
        if (!complete) {
            Json bad = Json::object();
            bad["format"] = "plynth-blender-result";
            bad["version"] = 1;
            bad["task"] = "probe";
            bad["job_id"] = job["job_id"];
            bad["ok"] = false;
            bad["error"] = Json{{"code", "bad_job"}, {"message", "The probe job has no user folders."}};
            bad["blender_version"] = version;
            bad["warnings"] = Json::array();
            bad["elapsed_ms"] = 1;
            bad["output"] = nullptr;
            writeResult(pathFrom(job["result_file"].get<std::string>()), bad);
            return 0;
        }
    }

    const bool isBuild = job["task"].get<std::string>() == "build";
    if (isBuild) {
        int index = 0;
        for (const char* step : kBuildSteps) progress(step, ++index, static_cast<int>(std::size(kBuildSteps)), "Fake build step");
    } else if (job["task"].get<std::string>() == "export") {
        int index = 0;
        for (const char* step : kExportSteps) progress(step, ++index, static_cast<int>(std::size(kExportSteps)), "Fake export step");
    } else {
        progress("import_source", 1, 2, "Fake import");
        progress("save_blend", 2, 2, "Fake save");
    }
    std::cout << "fake blender log line" << std::endl;

    if (mode == "hang") hangForever();
    if (mode == "crash") return 9;

    const fs::path resultFile = pathFrom(job["result_file"].get<std::string>());
    if (mode == "bad_result") {
        writeFile(resultFile, "{}");
        return 0;
    }

    const std::string task = job["task"].get<std::string>();
    Json result = Json::object();
    result["format"] = "plynth-blender-result";
    result["version"] = 1;
    result["task"] = task;
    result["job_id"] = job["job_id"];
    result["ok"] = true;
    result["error"] = nullptr;
    result["blender_version"] = version;
    result["warnings"] = Json::array();
    result["elapsed_ms"] = 5;

    const Json& params = job["params"];
    if (mode == "fail" || (mode == "no_thumbnail" && task == "render_thumbnail")) {
        const bool render = mode != "fail";
        result["ok"] = false;
        const bool build = task == "build";
        const bool exporting = task == "export";
        result["error"] = Json{{"code", render ? "render_failed" : build ? "save_failed" : exporting ? "export_failed" : "import_failed"},
                               {"message", render ? "Fake render failure" : build ? "Fake save failure." : exporting ? "Fake export failure." : "Fake import failure."}};
        result["output"] = nullptr;
        writeResult(resultFile, result);
        return 0;
    }

    if (mode == "refuse_partial" && task == "build" && params.contains("partial")) {
        result["ok"] = false;
        result["error"] = Json{{"code", "partial_refused"}, {"message", "The fake refuses to rebuild only some floors."}};
        result["output"] = nullptr;
        writeResult(resultFile, result);
        return 0;
    }

    if (mode == "unreadable" && task == "probe") {
        result["ok"] = false;
        result["error"] = Json{{"code", "preferences_unreadable"}, {"message", "The fake preferences cannot be read."}};
        result["output"] = nullptr;
        writeResult(resultFile, result);
        return 0;
    }

    if (mode == "several_materials" && task == "cleanup_material" && params["source"]["kind"] == "blend" &&
        params["source"]["material"].is_null()) {
        result["ok"] = false;
        result["error"] = Json{{"code", "several_materials"}, {"message", "The file has several materials: Brick, Wood. Name the one to take."}};
        result["output"] = nullptr;
        writeResult(resultFile, result);
        return 0;
    }

    if (task == "build") {
        result["output"] = buildOutput(params, mode);
    } else if (task == "export") {
        result["output"] = exportOutput(params, mode);
    } else if (task == "probe") {
        result["output"] = probeOutput(version);
    } else if (task == "cleanup_material") {
        result["output"] = materialOutput(params, mode);
    } else if (task == "cleanup_asset") {
        const fs::path folder = pathFrom(params["output_folder"].get<std::string>());
        const bool fromBlend = params["source"]["format"].get<std::string>() == "blend";
        const int turnX = params.value("rotate_x", 0);
        const int turnY = params.value("rotate_y", 0);
        const int turnZ = params.value("rotate_z", 0);
        const bool standsUp = turnX != 0 || turnY != 0;
        std::string blendText = fromBlend ? "CLEANED:" + params["source"]["file"].get<std::string>() : "FAKEBLEND";
        if (standsUp || turnZ != 0) blendText += ":turn=" + std::to_string(turnX) + "," + std::to_string(turnY) + "," + std::to_string(turnZ);
        writeFile(folder / "asset.blend", blendText);
        // A job with convert_glb gets asset.glb in the same run, as the real worker does. Mode no_glb fails it.
        Json glbOutput = Json::object();
        if (params.value("convert_glb", false)) {
            if (mode == "no_glb") {
                result["warnings"].push_back(Json{{"code", "glb_failed"}, {"message", "Fake asset.glb failure"}});
            } else {
                writeFile(folder / "asset.glb", tinyGlb());
                writeFile(folder / "asset-glb.json", "{}");
                glbOutput = Json{{"glb_file", "asset.glb"}, {"glb_manifest_file", "asset-glb.json"}};
            }
        }
        const bool fbxWritten = mode != "no_fbx";
        if (fbxWritten) writeFile(folder / "asset.fbx", "FAKEFBX");
        else result["warnings"].push_back(Json{{"code", "fbx_failed"}, {"message", "Fake asset.fbx failure"}});
        const bool wantThumbnail = params["thumbnail"]["render"].get<bool>();
        Json thumbnail = Json{{"file", nullptr}, {"engine", nullptr}, {"error", nullptr}};
        if (wantThumbnail && mode == "no_thumbnail") {
            thumbnail["error"] = "Fake render failure";
        } else if (wantThumbnail) {
            writeFile(folder / "thumb.png", tinyPng());
            thumbnail = Json{{"file", "thumb.png"}, {"engine", "eevee"}, {"error", nullptr}};
        }
        const bool zip = params["source"]["format"].get<std::string>() == "zip";
        Json output = measures(true);
        if (standsUp) output["size"] = Json{{"width", 0.5}, {"depth", 0.9}, {"height", 0.5}};
        Json textures = Json::array();
        Json maps = Json::object();
        for (const char* channel : {"base_color", "normal", "roughness", "metallic"}) {
            const std::string file = std::string("textures/maps/fake/") + channel + ".png";
            writeFile(folder / pathFrom(file), tinyPng());
            textures.push_back(file);
            maps[channel] = Json{{"file", file}, {"from", "file"}, {"detail", "fake.png"}};
        }
        for (const char* channel : {"opacity", "occlusion"}) maps[channel] = Json{{"file", nullptr}, {"from", "none"}, {"detail", ""}};
        output["textures"] = textures;
        output["material_maps"] = Json::array({Json{{"name", "Fake"}, {"maps", maps}, {"preview_maps", maps}}});
        output["blend_file"] = "asset.blend";
        output["fbx_file"] = fbxWritten ? Json("asset.fbx") : Json(nullptr);
        output["picked_file"] = zip ? Json("model.obj") : Json(nullptr);
        output["missing_textures"] = Json::array();
        output["thumbnail"] = thumbnail;
        output["supports"] = Json::array();
        output["parts"] = Json::array({Json{{"name", "fake_part"}, {"materials", Json::array({"Fake"})}, {"triangles", 12}}});
        Json ordered = Json::object();
        for (const char* key : {"blend_file", "fbx_file", "picked_file", "size", "triangles", "objects", "materials", "textures", "missing_textures", "material_maps", "thumbnail", "supports", "parts"}) {
            ordered[key] = output[key];
        }
        const std::string notes = readSmallFile(pathFrom(params["source"]["file"].get<std::string>() + ".source_info.json"));
        if (!notes.empty()) ordered["source_info"] = Json::parse(notes);
        if (params.contains("mount")) ordered["mount"] = fakeMount(params["mount"], true);
        for (const auto& [key, value] : glbOutput.items()) ordered[key] = value;
        result["output"] = ordered;
    } else if (task == "render_thumbnail") {
        const fs::path file = pathFrom(params["output_file"].get<std::string>());
        writeFile(file, tinyPng());
        Json output = measures(params["measure"].get<bool>());
        Json fbxName = nullptr;
        if (params["fbx_file"].is_string()) {
            if (mode == "no_fbx") {
                result["warnings"].push_back(Json{{"code", "fbx_failed"}, {"message", "Fake asset.fbx failure"}});
            } else {
                const fs::path fbx = pathFrom(params["fbx_file"].get<std::string>());
                writeFile(fbx, "FAKEFBX");
                fbxName = fbx.filename().string();
            }
        }
        output["fbx_file"] = fbxName;
        output["thumbnail"] = Json{{"file", pathFrom(params["output_file"].get<std::string>()).filename().string()},
                                   {"engine", "eevee"},
                                   {"error", nullptr}};
        if (params.contains("mount")) output["mount"] = fakeMount(params["mount"], false);
        result["output"] = output;
    } else if (task == "export_library_many") {
        result["output"] = libraryManyOutput(params);
    } else {
        result["ok"] = false;
        result["error"] = Json{{"code", "unknown_task"}, {"message", "The fake does not know this task."}};
        result["output"] = nullptr;
    }
    writeResult(resultFile, result);
    return 0;
}
