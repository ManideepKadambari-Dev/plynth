#include "plynth/core/ExportAssembly.h"

#include "AssemblyTransforms.h"

#include "../Sha1.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/GameplayData.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/LightBudgetPlan.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/LightReach.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kTagBuilding = "Plynth.Building";
constexpr double kPi = 3.14159265358979323846;
constexpr std::array<double, 3> kWarmWhite{1.0, 0.9, 0.8};
// A rotation below this many degrees counts as none.
constexpr double kFlatDegrees = 1e-6;
// A facing whose level part is shorter than this looks straight up or down.
constexpr double kVerticalFacing = 1e-9;
constexpr std::size_t kHashLettersInName = 6;
// The ground floor areas, in square metres, at which a building's size tag becomes Medium and then Large.
constexpr double kMediumArea = 100.0;
constexpr double kLargeArea = 300.0;
constexpr std::string_view kOutside = "Outside";

// Reads a JSON file; a discarded value when it cannot be opened or parsed.
Json readJsonFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return Json(Json::value_t::discarded);
    return Json::parse(in, nullptr, false);
}

// The SHA-1 of a file's bytes as 40 hex digits, empty when it cannot be read.
std::string fileSha1(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    Sha1 hash;
    std::vector<char> buffer(1 << 16);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) hash.add(buffer.data(), static_cast<std::size_t>(got));
    }
    return hash.finish();
}

// True for 40 lower case hex digits.
bool isHash40(const std::string& text)
{
    return text.size() == 40 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// The text with every character other than a letter, digit or underscore replaced by an underscore.
std::string plain(std::string_view text)
{
    std::string out(text);
    for (char& c : out) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') c = '_';
    }
    return out;
}

// The text in lower case.
std::string lower(std::string text)
{
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// The text with its first letter in upper case.
std::string capital(std::string text)
{
    if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return text;
}

// The text without a start, when it has it.
std::string withoutStart(const std::string& text, std::string_view start)
{
    return text.compare(0, start.size(), start) == 0 ? text.substr(start.size()) : text;
}

// A list of text in a JSON value; empty when it is not one.
std::vector<std::string> textsOf(const Json& value)
{
    std::vector<std::string> out;
    if (!value.is_array()) return out;
    for (const Json& item : value) {
        if (item.is_string()) out.push_back(item.get<std::string>());
    }
    return out;
}

// A text field of an object, empty when it is missing or not text.
std::string textField(const Json& object, const char* key)
{
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// A number field of an object, or the fallback.
double numberField(const Json& object, const char* key, double fallback)
{
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : fallback;
}

// Three numbers of a JSON list, or zeros.
Vec3 vec3Field(const Json& object, const char* key)
{
    Vec3 out{0.0, 0.0, 0.0};
    if (!object.is_object()) return out;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() != 3) return out;
    for (const Json& n : *it) {
        if (!n.is_number()) return out;
    }
    return {(*it)[0].get<double>(), (*it)[1].get<double>(), (*it)[2].get<double>()};
}

// An angle in degrees brought into 0 up to 360.
double turnDegrees(double degrees)
{
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) d += 360.0;
    return d;
}

}

// The transform of a 4 by 4 matrix given row by row with the position in the last column, in the building's frame.
// A matrix that turns the asset inside out has a negative X scale. Turns are the angles of R = Rz * Ry * Rx about the
// X, Y and Z axes in degrees, so the forward axis +X goes to (cos yaw cos pitch, sin yaw cos pitch, -sin pitch).
AssemblyTransform transformOfMatrix(const std::array<double, 16>& m)
{
    AssemblyTransform t;
    t.location = {m[3], m[7], m[11]};
    double sx = std::sqrt(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]);
    const double sy = std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
    const double sz = std::sqrt(m[2] * m[2] + m[6] * m[6] + m[10] * m[10]);
    const double determinant = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
    if (determinant < 0.0) sx = -sx;
    t.scale = {sx, sy, sz};
    const double ax = std::abs(sx) > 1e-12 ? std::abs(sx) : 1.0;
    const double ay = sy > 1e-12 ? sy : 1.0;
    const double az = sz > 1e-12 ? sz : 1.0;
    // The rotation matrix: columns divided by their lengths. A negative X scale is taken out of the first column.
    const double flip = sx < 0.0 ? -1.0 : 1.0;
    const double r00 = flip * m[0] / ax, r10 = flip * m[4] / ax, r20 = flip * m[8] / ax;
    const double r21 = m[9] / ay, r22 = m[10] / az;
    const double pitch = -std::asin(std::clamp(r20, -1.0, 1.0)) * 180.0 / kPi;
    const double yaw = std::atan2(r10, r00) * 180.0 / kPi;
    const double roll = std::atan2(r21, r22) * 180.0 / kPi;
    t.rotationZDegrees = turnDegrees(yaw);
    if (std::abs(pitch) > kFlatDegrees || std::abs(roll) > kFlatDegrees) t.rotation = Vec3{roll, pitch, yaw};
    return t;
}

namespace {

// The transform of something that looks along a unit direction (+X forward) from a place.
AssemblyTransform aimedTransform(const Vec3& place, const Vec3& facing)
{
    AssemblyTransform t;
    t.location = place;
    const double yaw = std::atan2(facing.y, facing.x) * 180.0 / kPi;
    const double pitch = -std::asin(std::clamp(facing.z, -1.0, 1.0)) * 180.0 / kPi;
    t.rotationZDegrees = turnDegrees(yaw);
    if (std::abs(pitch) > kFlatDegrees) t.rotation = Vec3{0.0, pitch, yaw};
    return t;
}

// The transform of a strip light piece: it looks along facing and its width axis (+Y) runs along the piece. Facing
// straight up or down gives no turn about Z of its own, so the piece's direction sets it; without that every cove and
// soffit light lay across the building and its long side ran through walls and slabs.
AssemblyTransform stripTransform(const Vec3& place, const Vec3& facing, const Vec3& along)
{
    AssemblyTransform t = aimedTransform(place, facing);
    const double level = std::hypot(facing.x, facing.y);
    const double alongLevel = std::hypot(along.x, along.y);
    if (level > kVerticalFacing || alongLevel < kVerticalFacing) return t;
    const double yaw = std::atan2(-along.x, along.y) * 180.0 / kPi;
    const double pitch = facing.z > 0.0 ? -90.0 : 90.0;
    t.rotationZDegrees = turnDegrees(yaw);
    t.rotation = Vec3{0.0, pitch, yaw};
    return t;
}

// The first characters of a hash, for the names of part meshes and components.
std::string shortHash(const std::string& hash)
{
    return hash.substr(0, std::min(kHashLettersInName, hash.size()));
}

// What the materials file says: the material key of each slot name and each catalog id, and a hash of every entry.
struct MaterialFacts {
    std::map<std::string, std::string> keyOfSlot;
    std::map<std::string, std::string> keyOfCatalog;
    std::vector<AssemblyMaterial> materials;
};

// Reads the materials file of the export. Empty facts when there is none.
MaterialFacts readMaterialFacts(const fs::path& file)
{
    MaterialFacts facts;
    if (file.empty()) return facts;
    const Json json = readJsonFile(file);
    if (!json.is_object()) return facts;
    if (json.contains("materials") && json["materials"].is_array()) {
        for (const Json& entry : json["materials"]) {
            const std::string key = textField(entry, "key");
            if (key.empty()) continue;
            facts.materials.push_back({key, sha1Hex(entry.dump()), true});
            const std::string catalog = textField(entry, "material");
            if (!catalog.empty() && !facts.keyOfCatalog.contains(catalog)) facts.keyOfCatalog[catalog] = key;
        }
    }
    if (json.contains("slots") && json["slots"].is_array()) {
        for (const Json& entry : json["slots"]) {
            const std::string slot = textField(entry, "slot");
            const std::string material = textField(entry, "material");
            if (!slot.empty() && !material.empty()) facts.keyOfSlot[slot] = material;
        }
    }
    std::sort(facts.materials.begin(), facts.materials.end(), [](const AssemblyMaterial& a, const AssemblyMaterial& b) { return a.key < b.key; });
    return facts;
}

// The material key of each slot name; an empty text for a slot the materials file does not know.
std::vector<std::string> materialsOfSlots(const std::vector<std::string>& slots, const MaterialFacts& facts)
{
    std::vector<std::string> out;
    for (const std::string& slot : slots) {
        const auto it = facts.keyOfSlot.find(slot);
        out.push_back(it == facts.keyOfSlot.end() ? std::string() : it->second);
    }
    return out;
}

// What the assembly makes while it goes: names already taken.
struct Names {
    std::set<std::string> meshIds;
    std::set<std::string> components;

    // A mesh id that is not taken yet: the wanted one, or with _2, _3 and so on after it.
    std::string meshId(const std::string& wanted)
    {
        return unique(meshIds, wanted);
    }

    // A component name that is not taken yet.
    std::string component(const std::string& wanted)
    {
        return unique(components, wanted);
    }

private:
    static std::string unique(std::set<std::string>& taken, const std::string& wanted)
    {
        std::string name = wanted;
        for (int number = 2; !taken.insert(name).second; ++number) name = wanted + "_" + std::to_string(number);
        return name;
    }
};

// The collision a library asset of a kind has in the library: its own hull for furniture, a box for the
// kinds that are solid, nothing for doors and windows, which are walked through.
AssemblyCollision libraryCollision(std::string_view kind)
{
    if (kind == "door" || kind == "window") return AssemblyCollision::None;
    if (kind == "item") return AssemblyCollision::Ucx;
    return AssemblyCollision::Box;
}

// Every mesh of the export by name, with the file it was written in.
struct WrittenMesh {
    const ExportMeshOutput* mesh = nullptr;
    std::string file;
    std::string role;
};

// The meshes the export report lists, by mesh name.
std::map<std::string, WrittenMesh> writtenMeshes(const ExportReport& report)
{
    std::map<std::string, WrittenMesh> out;
    for (const ExportFileOutput& file : report.fileOutputs) {
        for (const ExportMeshOutput& mesh : file.meshes) out.emplace(mesh.name, WrittenMesh{&mesh, file.file, file.role});
    }
    return out;
}

// The collision a written mesh carries.
AssemblyCollision collisionOf(const ExportMeshOutput& mesh, AssemblyCollision fallback)
{
    if (const auto named = assemblyCollisionFromName(mesh.collision)) return *named;
    return fallback;
}

// The send group of a shell mesh: "shell_inside" or "shell_outside" for a mesh of a building whose inside was set apart
// (issue 123), "shell" for every other.
std::string shellGroup(const std::string& zone)
{
    if (zone == "inside") return "shell_inside";
    if (zone == "outside") return "shell_outside";
    return "shell";
}

// True for a part or library kind that is made for the outside: everything but furniture. The
// outside only Blueprint takes the parts it tags so.
bool outsideKind(std::string_view kind)
{
    return kind != "item";
}

// The shell meshes: every mesh of every group file that is not a file of parts, one assembly mesh and one component
// each, in file order then mesh order.
void addShell(const ExportReport& report, const std::string& stem, const MaterialFacts& facts, Names& names, ExportAssembly& out)
{
    for (const ExportFileOutput& file : report.fileOutputs) {
        if (file.role == "parts") continue;
        std::vector<ExportMeshOutput> meshes = file.meshes;
        if (meshes.empty()) {
            ExportMeshOutput whole;
            whole.name = "SM_" + plain(fs::path(file.file).stem().string());
            meshes.push_back(whole);
        }
        std::vector<const ExportMeshOutput*> ordered;
        for (const ExportMeshOutput& mesh : meshes) ordered.push_back(&mesh);
        std::stable_sort(ordered.begin(), ordered.end(), [](const ExportMeshOutput* a, const ExportMeshOutput* b) { return a->name < b->name; });
        for (const ExportMeshOutput* mesh : ordered) {
            const std::string bare = withoutStart(mesh->name, "SM_");
            AssemblyMesh m;
            m.id = names.meshId("shell_" + plain(bare));
            m.role = AssemblyMeshRole::Shell;
            m.file = file.file;
            m.asset = mesh->name;
            m.folder = "Meshes/Shell";
            m.hash = isHash40(mesh->hash) ? mesh->hash : sha1Hex("shell|" + file.file + "|" + mesh->name + "|" + std::to_string(mesh->triangles));
            m.translucent = mesh->translucent;
            m.slotNames = mesh->slotNames;
            m.collision = collisionOf(*mesh, mesh->translucent ? AssemblyCollision::None : AssemblyCollision::Ucx);

            AssemblyComponent c;
            std::string suffix = withoutStart(bare, stem);
            suffix = withoutStart(suffix, "_");
            c.name = names.component("Shell_" + (suffix.empty() ? std::string("Main") : plain(suffix)));
            c.kind = AssemblyComponentKind::Mesh;
            c.group = shellGroup(mesh->zone);
            c.mesh = m.id;
            c.materials = materialsOfSlots(m.slotNames, facts);
            out.meshes.push_back(std::move(m));
            out.components.push_back(std::move(c));
        }
    }
}

// The outside only version (issue 256): one assembly mesh and one component, group "exterior", for each mesh of its
// file, from the data file the worker wrote beside it. A mesh keeps the slot Window_Back of the back planes, which no
// materials file entry covers, so a fake interior can take it later.
void addExterior(const ExportReport& report, const std::string& stem, const MaterialFacts& facts, Names& names, ExportAssembly& out)
{
    if (report.exteriorFile.empty() || report.exteriorData.empty()) return;
    const Json json = readJsonFile(report.exteriorData);
    if (!json.is_object() || !json.contains("meshes") || !json["meshes"].is_array()) return;
    const std::string file = textField(json, "file").empty() ? pathToUtf8(report.exteriorFile.filename()) : textField(json, "file");
    std::vector<const Json*> entries;
    for (const Json& entry : json["meshes"]) {
        if (entry.is_object() && !textField(entry, "name").empty()) entries.push_back(&entry);
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Json* a, const Json* b) { return textField(*a, "name") < textField(*b, "name"); });
    for (const Json* entryPointer : entries) {
        const Json& entry = *entryPointer;
        const std::string name = textField(entry, "name");
        const std::string bare = withoutStart(name, "SM_");
        AssemblyMesh m;
        m.id = names.meshId("exterior_" + plain(bare));
        m.role = AssemblyMeshRole::Exterior;
        m.file = file;
        m.asset = name;
        m.folder = "Meshes/Exterior";
        const std::string hash = textField(entry, "hash");
        m.hash = isHash40(hash) ? hash : sha1Hex("exterior|" + file + "|" + name + "|" + std::to_string(report.exteriorTriangles));
        m.translucent = entry.contains("translucent") && entry["translucent"].is_boolean() && entry["translucent"].get<bool>();
        m.slotNames = entry.contains("slot_names") ? textsOf(entry["slot_names"]) : std::vector<std::string>();
        m.collision = assemblyCollisionFromName(textField(entry, "collision")).value_or(AssemblyCollision::None);

        AssemblyComponent c;
        std::string suffix = withoutStart(bare, stem);
        suffix = withoutStart(suffix, "_");
        c.name = names.component("Shell_" + (suffix.empty() ? std::string("Exterior") : plain(suffix)));
        c.kind = AssemblyComponentKind::Mesh;
        c.group = "exterior";
        c.mesh = m.id;
        c.tags = {"Plynth.Exterior"};
        c.materials = materialsOfSlots(m.slotNames, facts);
        out.meshes.push_back(std::move(m));
        out.components.push_back(std::move(c));
    }
}

// The kit pieces, when the shell does not hold the walls they cover: one mesh for each used piece, and one instanced
// component for each piece and set of materials. Without the walls taken out of the shell the kit only lists its
// meshes, because placing them would draw every wall twice.
void addKit(const ExportReport& report, const ModularKit& kit, const MaterialFacts& facts, Names& names, ExportAssembly& out)
{
    std::map<std::string, const KitPiece*> pieceById;
    for (const KitPiece& piece : kit.pieces) pieceById[piece.id] = &piece;
    const std::string kitFile = report.kit.file.empty() ? std::string("kit.fbx") : pathToUtf8(report.kit.file.filename());
    std::map<std::string, std::string> meshOfPiece;
    for (const KitPiece& piece : kit.pieces) {
        AssemblyMesh m;
        m.id = names.meshId("kit:" + piece.id);
        m.role = AssemblyMeshRole::Kit;
        m.file = kitFile;
        m.asset = piece.mesh.empty() ? std::string(kKitMeshPrefix) + piece.id : piece.mesh;
        m.folder = "Kit/" + capital(std::string(kitPieceKindName(piece.kind)));
        // A kit that replaces the walls gives the glass of its pieces to the building's glass mesh (0.6.0), so its pieces
        // differ from those of a kit that is only listed, and from those of an older send.
        m.hash = sha1Hex("kit|" + piece.id + "|" + piece.hash + (report.kit.replacesWalls ? "|glass_apart" : ""));
        m.slotNames = piece.slotNames;
        m.collision = piece.collision.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx;
        meshOfPiece[piece.id] = m.id;
        out.meshes.push_back(std::move(m));
    }
    if (!report.kit.replacesWalls) return;

    // One component for each material set of each piece (kitMaterialSets): the slot names go through the materials
    // file's slot table, else the catalog material through its key, else the slot keeps the neutral look.
    // A piece the worker joined into the shell's meshes (mergeParts) is drawn there and placed nowhere else.
    const std::set<std::string> merged(report.kit.mergedPieces.begin(), report.kit.mergedPieces.end());
    for (const KitMaterialSet& set : kitMaterialSets(kit)) {
        const auto piece = pieceById.find(set.piece);
        if (piece == pieceById.end() || set.placements.empty() || merged.count(set.piece)) continue;
        AssemblyComponent c;
        c.name = names.component("Kit_" + plain(set.piece) + "_" + std::to_string(set.index));
        c.kind = AssemblyComponentKind::Instanced;
        c.group = "shell";
        c.mesh = meshOfPiece[set.piece];
        for (std::size_t i = 0; i < piece->second->slotNames.size(); ++i) {
            std::string key;
            if (i < set.slotNames.size()) {
                const auto bySlot = facts.keyOfSlot.find(set.slotNames[i]);
                if (bySlot != facts.keyOfSlot.end()) key = bySlot->second;
            }
            if (key.empty() && i < set.materials.size()) {
                const auto byCatalog = facts.keyOfCatalog.find(set.materials[i]);
                if (byCatalog != facts.keyOfCatalog.end()) key = byCatalog->second;
            }
            c.materials.push_back(key);
        }
        for (const std::size_t index : set.placements) {
            if (index >= kit.placements.size()) continue;
            const KitPlacement& p = kit.placements[index];
            AssemblyInstance instance;
            instance.transform.location = p.location;
            instance.transform.rotationZDegrees = turnDegrees(p.rotationZ * 180.0 / kPi);
            c.instances.push_back(std::move(instance));
        }
        out.components.push_back(std::move(c));
    }
}

// The model of a record of a placements file: the hash and collision the worker gave a Plynth-made part, when it did.
struct ModelFacts {
    bool present = false;
    std::string kind;
    std::string hash;
    std::string collision;
};

// Reads the "model" object of a placements record.
ModelFacts modelOf(const Json& record)
{
    ModelFacts facts;
    if (!record.is_object() || !record.contains("model") || !record["model"].is_object()) return facts;
    facts.present = true;
    facts.kind = textField(record["model"], "kind");
    facts.hash = textField(record["model"], "hash");
    facts.collision = textField(record["model"], "collision");
    return facts;
}

// The transform of each placement of a record, in file order.
std::vector<AssemblyTransform> placementsOf(const Json& record)
{
    std::vector<AssemblyTransform> out;
    if (!record.contains("placements") || !record["placements"].is_array()) return out;
    for (const Json& placement : record["placements"]) {
        if (!placement.is_object() || !placement.contains("matrix") || !placement["matrix"].is_array() || placement["matrix"].size() != 16) continue;
        std::array<double, 16> m{};
        bool good = true;
        for (std::size_t i = 0; i < 16; ++i) {
            const Json& n = placement["matrix"][i];
            if (!n.is_number()) good = false;
            else m[i] = n.get<double>();
        }
        if (good) out.push_back(transformOfMatrix(m));
    }
    return out;
}

// The parts file and the instances file: a mesh and a component for each model the export wrote once, and one for
// each library asset and variant.
void addPlacedMeshes(const ExportReport& report, const std::map<std::string, WrittenMesh>& written, const MaterialFacts& facts, Names& names,
                     ExportAssembly& out)
{
    for (const fs::path& file : {report.partsData, report.instancesData}) {
        if (file.empty()) continue;
        const Json json = readJsonFile(file);
        if (!json.is_object() || !json.contains("meshes") || !json["meshes"].is_array()) continue;
        const std::string fbx = textField(json, "file");
        std::vector<const Json*> records;
        for (const Json& record : json["meshes"]) {
            if (record.is_object()) records.push_back(&record);
        }
        std::stable_sort(records.begin(), records.end(), [](const Json* a, const Json* b) { return textField(*a, "mesh") < textField(*b, "mesh"); });
        for (const Json* recordPointer : records) {
            const Json& record = *recordPointer;
            const std::string meshName = textField(record, "mesh");
            const std::vector<AssemblyTransform> transforms = placementsOf(record);
            if (meshName.empty() || transforms.empty()) continue;
            const std::string kind = textField(record, "kind");
            const Json& library = record.contains("library") ? record["library"] : Json();
            const auto found = written.find(meshName);
            const ExportMeshOutput* mesh = found == written.end() ? nullptr : found->second.mesh;

            AssemblyMesh m;
            AssemblyComponent c;
            c.group = "props";
            if (library.is_object()) {
                const std::string asset = textField(library, "asset");
                const std::string variant = textField(library, "variant");
                m.id = names.meshId("library:" + asset + (variant.empty() ? std::string() : ":" + variant));
                m.role = AssemblyMeshRole::Library;
                m.file = "Library/" + meshName + ".fbx";
                m.asset = meshName;
                m.folder = "Library";
                m.hash = sha1Hex("library|" + asset + "|" + variant);
                m.collision = libraryCollision(kind);
                c.name = names.component("Lib_" + plain(asset) + "_" + (variant.empty() ? std::string("0") : plain(variant)));
                c.tags = {"Plynth.Library", "Library.Asset:" + asset};
                if (!variant.empty()) c.tags.push_back("Library.Variant:" + variant);
                if (outsideKind(kind)) c.tags.push_back("Plynth.Outside");
            } else {
                const ModelFacts model = modelOf(record);
                const std::string partKind = lower(plain(model.kind.empty() ? kind : model.kind));
                std::string hash = isHash40(model.hash) ? model.hash : (mesh && isHash40(mesh->hash) ? mesh->hash : sha1Hex("part|" + meshName));
                m.id = names.meshId("part_" + partKind + "_" + shortHash(hash));
                m.role = AssemblyMeshRole::Part;
                m.file = found != written.end() ? found->second.file : fbx;
                m.asset = meshName;
                m.folder = "Meshes/Parts";
                m.hash = mesh && isHash40(mesh->hash) ? mesh->hash : hash;
                m.translucent = mesh && mesh->translucent;
                if (mesh) m.slotNames = mesh->slotNames;
                if (const auto named = assemblyCollisionFromName(model.collision)) m.collision = *named;
                else if (mesh) m.collision = collisionOf(*mesh, AssemblyCollision::None);
                else m.collision = AssemblyCollision::None;
                c.name = names.component("Part_" + shortHash(hash) + "_0");
                c.tags = {"Plynth.Part", "Part.Kind:" + partKind};
                if (outsideKind(partKind)) c.tags.push_back("Plynth.Outside");
                c.materials = materialsOfSlots(m.slotNames, facts);
            }
            if (m.file.empty()) m.file = meshName + ".fbx";
            c.mesh = m.id;
            if (transforms.size() == 1 && !library.is_object()) {
                c.kind = AssemblyComponentKind::Mesh;
                c.transform = transforms.front();
            } else {
                c.kind = AssemblyComponentKind::Instanced;
                for (const AssemblyTransform& t : transforms) {
                    AssemblyInstance instance;
                    instance.transform = t;
                    c.instances.push_back(std::move(instance));
                }
            }
            out.meshes.push_back(std::move(m));
            out.components.push_back(std::move(c));
        }
    }
}

// The file of the moving pieces' data next to the export's other files, empty when there is none.
fs::path openingsDataFile(const ExportReport& report)
{
    fs::path folder = report.reportFile.parent_path();
    if (folder.empty()) folder = report.materialsFile.parent_path();
    if (folder.empty()) return {};
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = pathToUtf8(it->path().filename());
        const std::string tail(kOpeningsDataSuffix);
        if (it->is_regular_file(ec) && name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0) found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    return found.empty() ? fs::path() : found.front();
}

// The door leaves and window sashes that swing: one mesh and one door or window component each.
void addOpenings(const ExportReport& report, const MaterialFacts& facts, Names& names, ExportAssembly& out)
{
    const fs::path dataFile = openingsDataFile(report);
    if (dataFile.empty()) return;
    const Json json = readJsonFile(dataFile);
    if (!json.is_object() || !json.contains("pieces") || !json["pieces"].is_array()) return;
    const std::string fbx = textField(json, "file");
    std::vector<const Json*> pieces;
    for (const Json& piece : json["pieces"]) {
        if (piece.is_object()) pieces.push_back(&piece);
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](const Json* a, const Json* b) {
        if (textField(*a, "opening") != textField(*b, "opening")) return textField(*a, "opening") < textField(*b, "opening");
        return textField(*a, "mesh") < textField(*b, "mesh");
    });
    for (const Json* piecePointer : pieces) {
        const Json& piece = *piecePointer;
        const std::string meshName = textField(piece, "mesh");
        const std::string opening = textField(piece, "opening");
        const std::string kind = textField(piece, "kind");
        if (meshName.empty() || opening.empty() || (kind != "door" && kind != "window")) continue;
        const Vec3 hinge = vec3Field(piece, "hinge");

        AssemblyMesh m;
        m.id = names.meshId("opening_" + plain(meshName));
        m.role = AssemblyMeshRole::Opening;
        m.file = fbx.empty() ? meshName + ".fbx" : fbx;
        m.asset = meshName;
        m.folder = "Meshes/Openings";
        const std::string hash = textField(piece, "hash");
        m.hash = isHash40(hash) ? hash : sha1Hex("opening|" + meshName + "|" + kind + "|" + piece.dump());
        m.translucent = kind == "window";
        m.slotNames = piece.contains("slots") ? textsOf(piece["slots"]) : std::vector<std::string>();
        m.collision = assemblyCollisionFromName(textField(piece, "collision")).value_or(AssemblyCollision::Ucx);

        AssemblyComponent c;
        c.name = names.component((kind == "door" ? "Door_" : "Window_") + plain(opening));
        c.kind = kind == "door" ? AssemblyComponentKind::Door : AssemblyComponentKind::Window;
        c.group = "openings";
        c.opening = opening;
        c.leafMesh = m.id;
        c.hinge = hinge;
        c.transform.location = hinge;
        c.openAngle = numberField(piece, "open_angle", 90.0);
        c.tags = {kind == "door" ? "Plynth.Door" : "Plynth.Window"};
        if (report.interiorSplit && std::find(report.interiorSplit->insideOpenings.begin(), report.interiorSplit->insideOpenings.end(), opening) !=
                                        report.interiorSplit->insideOpenings.end()) {
            c.tags.push_back("Plynth.Inside");
        }
        c.materials = materialsOfSlots(m.slotNames, facts);
        out.meshes.push_back(std::move(m));
        out.components.push_back(std::move(c));
    }
}

// The tags that tell which room something is in: "Room:<id>" ("Room:Outside" for none) and, when the room has a
// type, "Room.<Type>", the group a game finds all the kitchen lights or kitchen doors by.
std::vector<std::string> roomTags(const Plan& plan, const std::optional<Id>& room)
{
    if (!room || room->empty()) return {"Room:" + std::string(kOutside)};
    std::vector<std::string> tags{"Room:" + *room};
    for (const Floor& floor : plan.floors) {
        for (const Room& r : floor.rooms) {
            if (r.id == *room && r.type && !r.type->empty()) tags.push_back("Room." + capital(plain(*r.type)));
        }
    }
    return tags;
}

// The light tag followed by the tags of the room the light is in.
std::vector<std::string> lightTags(const Plan& plan, const std::optional<Id>& room)
{
    std::vector<std::string> tags{"Plynth.Light"};
    for (std::string& tag : roomTags(plan, room)) tags.push_back(std::move(tag));
    return tags;
}

// The room of the light at an index of a list of gameplay lights, when the list has it with that id.
std::optional<Id> roomOfLight(const std::vector<GameplayLight>& lights, std::size_t index, const Id& id)
{
    if (index < lights.size() && lights[index].id == id) return lights[index].room;
    return std::nullopt;
}

// The light the build made for a light marker, or null when the build has no light of that id.
const LightBuild* markerBuild(const BuildPlan& geometry, const Id& id)
{
    for (const FloorFinish& finish : geometry.finish) {
        for (const LightBuild& light : finish.lights) {
            if (light.id == id) return &light;
        }
    }
    return nullptr;
}

// The kind of the light strip of an id; a cove for the hidden strips of a false ceiling, which have none.
LightStripKind stripKind(const Plan& plan, const Id& id)
{
    for (const Floor& floor : plan.floors) {
        for (const LightStrip& strip : floor.lightStrips) {
            if (strip.id == id) return strip.kind;
        }
    }
    return LightStripKind::Cove;
}

// A wall lamp outside every room shines away from its wall and this far down, as a spot light with these half angles.
constexpr double kWallLampTiltDegrees = 30.0;
constexpr double kWallLampOuterDegrees = 75.0;
constexpr double kWallLampInnerDegrees = 40.0;

// The way a wall lamp outside every room shines: away from its wall and tilted down. Empty when it hangs on no wall.
std::optional<Vec3> wallLampFacing(const GameplayData& data, const Vec3& at)
{
    const std::optional<Vec3> away = awayFromWall(data, at);
    if (!away) return std::nullopt;
    const double tilt = kWallLampTiltDegrees * kPi / 180.0;
    return Vec3{away->x * std::cos(tilt), away->y * std::cos(tilt), -std::sin(tilt)};
}

// Makes a light component a spot light that shines along facing with the wall lamp's cone.
void makeWallLamp(AssemblyComponent& c, const Vec3& at, const Vec3& facing)
{
    c.light = AssemblyLightKind::Spot;
    c.transform = aimedTransform(at, facing);
    c.coneAngles = {kWallLampInnerDegrees, kWallLampOuterDegrees};
}

// The shadow and range a light component gets from the light plan, when the plan holds its light. A range the user
// chose wins over the one the piece reaches.
void applyPlanned(AssemblyComponent& c, const PlannedLight* planned)
{
    if (!planned) return;
    c.castShadows = planned->shadow;
    if (planned->range && !planned->fitted) c.radius = *planned->range;
}

// Keeps the glow of a glow only strip: the luminance its glowing face needs to give the strip's lumens, the largest
// of its pieces.
void addGlow(ExportAssembly& out, const Id& id, const std::string& material, double nits)
{
    for (AssemblyGlow& glow : out.glow) {
        if (glow.light == id) {
            glow.nits = std::max(glow.nits, nits);
            return;
        }
    }
    out.glow.push_back({id, material, nits});
}

// True when the build gives a lamp asset's lights for the light marker of an id: its asset carries lights.
bool lampGivesLights(const BuildPlan& geometry, const Id& id)
{
    for (const std::vector<SpotLight>& floor : geometry.spotLights) {
        for (const SpotLight& spot : floor) {
            if (spot.id == id) return true;
        }
    }
    return false;
}

// The lights of the plan and the build: markers as point lights, strips as rect lights, downlights as spot lights.
// Each carries the tags of its room, so a game can switch the lights of one room. Brightness comes from the build
// (LightOutput.h); the range ends at the far corner of the light's room, or for a light outside every room at the
// nearest wall face in front of it (LightReach.h). A wall lamp outside every room shines away from its wall. With a
// light plan (LightBudgetPlan.h) each light takes its shadow and chosen range from it, and a glow only light gives no
// component, only its strip's glow; without one markers, spots and the strips along walls and slab edges cast
// shadows and step strips do not.
void addLights(const Plan& plan, const BuildPlan& geometry, const GameplayData& data, const LightBudgetPlan* lights,
               const MaterialFacts& facts, Names& names, ExportAssembly& out)
{
    const auto plannedOf = [&](const Id& id) -> const PlannedLight* { return lights && lights->enabled ? lights->find(id) : nullptr; };
    for (const GameplayLight& marker : planLights(plan)) {
        // A marker whose lamp asset carries lights gives those, below, in place of its own (issue 291).
        if (lampGivesLights(geometry, marker.id)) continue;
        const PlannedLight* planned = plannedOf(marker.id);
        if (planned && !planned->real) continue;
        AssemblyComponent c;
        c.name = names.component("Light_" + plain(marker.id));
        c.kind = AssemblyComponentKind::Light;
        c.group = "props";
        c.light = AssemblyLightKind::Point;
        c.transform.location = marker.position;
        const LightBuild* built = markerBuild(geometry, marker.id);
        c.intensityLm = built ? lumensOfBlenderWatts(built->power) : markerLumens(marker.kind, 0.0);
        c.color = built ? std::array<double, 3>{built->colour.x, built->colour.y, built->colour.z} : kWarmWhite;
        std::optional<Vec3> facing;
        if (!marker.room && marker.kind == LightKind::Wall) facing = wallLampFacing(data, marker.position);
        if (facing) makeWallLamp(c, marker.position, *facing);
        c.radius = pieceRange(data, marker.room, marker.position, facing, c.intensityLm);
        c.castShadows = true;
        applyPlanned(c, planned);
        c.tags = lightTags(plan, marker.room);
        out.components.push_back(std::move(c));
    }
    const auto stripSlot = facts.keyOfSlot.find("Light_Strip");
    const std::string stripMaterial = stripSlot == facts.keyOfSlot.end() ? std::string() : stripSlot->second;
    const std::vector<GameplayLight> stripRooms = planStripLights(plan, geometry.stripLights);
    std::size_t stripIndex = 0;
    for (const std::vector<StripLight>& floor : geometry.stripLights) {
        std::map<std::string, int> counts;
        for (const StripLight& strip : floor) {
            const std::optional<Id> room = roomOfLight(stripRooms, stripIndex++, strip.id);
            const double length = std::sqrt((strip.end.x - strip.start.x) * (strip.end.x - strip.start.x) +
                                            (strip.end.y - strip.start.y) * (strip.end.y - strip.start.y) +
                                            (strip.end.z - strip.start.z) * (strip.end.z - strip.start.z));
            const double lumens = lumensOfBlenderWatts(strip.power);
            const PlannedLight* planned = plannedOf(strip.id);
            if (planned && !planned->real) {
                addGlow(out, strip.id, stripMaterial, glowNits(lumens, length * strip.width));
                continue;
            }
            AssemblyComponent c;
            c.name = names.component("Light_" + plain(strip.id) + "_" + std::to_string(++counts[strip.id]));
            c.kind = AssemblyComponentKind::Light;
            c.group = "props";
            c.light = AssemblyLightKind::Rect;
            const Vec3 middle{(strip.start.x + strip.end.x) / 2.0, (strip.start.y + strip.end.y) / 2.0, (strip.start.z + strip.end.z) / 2.0};
            c.transform = stripTransform(middle, strip.facing,
                                         Vec3{strip.end.x - strip.start.x, strip.end.y - strip.start.y, strip.end.z - strip.start.z});
            c.intensityLm = lumens;
            c.color = {strip.colour.x, strip.colour.y, strip.colour.z};
            c.radius = pieceRange(data, room, middle, strip.facing, c.intensityLm);
            c.rectSize = {std::max(length, 0.001), std::max(strip.width, 0.001)};
            c.castShadows = stripCastsShadows(stripKind(plan, strip.id));
            applyPlanned(c, planned);
            c.tags = lightTags(plan, room);
            out.components.push_back(std::move(c));
        }
    }
    const std::vector<GameplayLight> spotRooms = planSpotLights(plan, geometry.spotLights);
    std::size_t spotIndex = 0;
    for (const std::vector<SpotLight>& floor : geometry.spotLights) {
        std::map<std::string, int> counts;
        for (const SpotLight& spot : floor) {
            const std::optional<Id> room = roomOfLight(spotRooms, spotIndex++, spot.id);
            const PlannedLight* planned = plannedOf(spot.id);
            if (planned && !planned->real) continue;
            AssemblyComponent c;
            c.name = names.component("Light_" + plain(spot.id) + "_" + std::to_string(++counts[spot.id]));
            c.kind = AssemblyComponentKind::Light;
            c.group = "props";
            // The light of a lamp asset can be a point or a rect light; a downlight is a spot light.
            c.light = spot.type == "point" ? AssemblyLightKind::Point
                      : spot.type == "rect" ? AssemblyLightKind::Rect
                                            : AssemblyLightKind::Spot;
            std::optional<Vec3> facing;
            if (c.light == AssemblyLightKind::Point) {
                c.transform.location = spot.position;
                // A tube lies along the light's forward axis (issue 294).
                if (spot.length > 0.0) c.transform = aimedTransform(spot.position, spot.facing);
                else if (!room) facing = wallLampFacing(data, spot.position);
            } else {
                c.transform = aimedTransform(spot.position, spot.facing);
                facing = spot.facing;
            }
            c.intensityLm = lumensOfBlenderWatts(spot.power);
            c.color = {spot.colour.x, spot.colour.y, spot.colour.z};
            if (c.light == AssemblyLightKind::Spot) {
                // The build gives the full cone; the engine wants half angles, the inner one half of the outer.
                const double outer = std::clamp(spot.angle / 2.0, 1.0, 90.0);
                c.coneAngles = {outer / 2.0, outer};
            } else if (c.light == AssemblyLightKind::Rect) {
                c.rectSize = {std::max(spot.width, 0.001), std::max(spot.height, 0.001)};
            } else if (facing) {
                makeWallLamp(c, spot.position, *facing);
            }
            // The bulb's size (issue 294): soft shadows as wide as the bulb, and a tube along the light's forward axis.
            c.sourceRadius = spot.radius;
            c.softSourceRadius = spot.radius;
            c.sourceLength = spot.length;
            c.radius = pieceRange(data, room, spot.position, facing, c.intensityLm);
            c.castShadows = true;
            applyPlanned(c, planned);
            c.fixture = spot.id;
            c.ies = spot.ies;
            c.iesBrightness = spot.iesBrightness;
            c.tags = lightTags(plan, room);
            out.components.push_back(std::move(c));
        }
    }
}

// The most lights that cast shadows whose reach holds one place, tried at the place of every such light: what
// Virtual Shadow Maps draw on one pixel there at worst.
int shadowOverlap(const ExportAssembly& assembly)
{
    std::vector<const AssemblyComponent*> shadowed;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind == AssemblyComponentKind::Light && c.castShadows) shadowed.push_back(&c);
    }
    int most = 0;
    for (const AssemblyComponent* at : shadowed) {
        int count = 0;
        for (const AssemblyComponent* light : shadowed) {
            const double dx = at->transform.location.x - light->transform.location.x;
            const double dy = at->transform.location.y - light->transform.location.y;
            const double dz = at->transform.location.z - light->transform.location.z;
            if (std::sqrt(dx * dx + dy * dy + dz * dz) <= light->radius) ++count;
        }
        most = std::max(most, count);
    }
    return most;
}

// Adds the tags of the two rooms a door joins, front side first, from the gameplay doors.
void addRoomTags(const Plan& plan, const GameplayData& data, std::string_view opening, std::vector<std::string>& tags)
{
    for (const GameplayDoor& door : data.doors) {
        if (door.id != opening) continue;
        for (const std::optional<Id>& room : {door.roomFront, door.roomBack}) {
            for (std::string& tag : roomTags(plan, room)) {
                if (std::find(tags.begin(), tags.end(), tag) == tags.end()) tags.push_back(std::move(tag));
            }
        }
        return;
    }
}

// Adds to each door component the tags of the two rooms its door joins, so a game knows which rooms a door connects.
void addDoorRooms(const Plan& plan, const GameplayData& data, ExportAssembly& out)
{
    for (AssemblyComponent& c : out.components) {
        if (c.kind == AssemblyComponentKind::Door) addRoomTags(plan, data, c.opening, c.tags);
    }
}

// The ground floor of the plan: the one the plan names, else the lowest floor at or above ground level.
std::optional<std::size_t> groundFloorIndex(const Plan& plan, const std::vector<double>& levels)
{
    if (plan.floors.empty()) return std::nullopt;
    if (plan.groundFloor) {
        for (std::size_t i = 0; i < plan.floors.size(); ++i) {
            if (plan.floors[i].id == *plan.groundFloor) return i;
        }
    }
    for (std::size_t i = 0; i < plan.floors.size() && i < levels.size(); ++i) {
        if (levels[i] > -1e-6) return i;
    }
    return std::size_t(0);
}

// The area of a ring, positive when it turns anticlockwise.
double ringArea(const std::vector<Vec2>& ring)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum / 2.0;
}

// The footprint line of the ground floor and the front door marker, for PCG. Returns the area inside the
// footprint in square metres, 0 when there is none.
double addSiteMarkers(const Project& project, const BuildPlan& geometry, Names& names, ExportAssembly& out)
{
    const Plan& plan = project.plan;
    const std::vector<double> levels = floorElevations(plan);
    const std::optional<std::size_t> ground = groundFloorIndex(plan, levels);
    if (!ground || *ground >= geometry.floors.size() || *ground >= levels.size()) return 0.0;
    const FloorBuild& floor = geometry.floors[*ground];

    // The outline: the largest slab polygon of the ground floor, else the largest room floor.
    const std::vector<Vec2>* best = nullptr;
    double bestArea = 0.0;
    const auto consider = [&](const std::vector<Vec2>& ring) {
        const double area = std::abs(ringArea(ring));
        if (ring.size() >= 3 && area > bestArea) {
            best = &ring;
            bestArea = area;
        }
    };
    for (const WorldPolygon& polygon : floor.slab.polygons) consider(polygon.outline);
    if (!best) {
        for (const RoomBuild& room : floor.rooms) {
            for (const WorldPolygon& polygon : room.polygons) consider(polygon.outline);
        }
    }
    if (best) {
        AssemblyComponent spline;
        spline.name = names.component("Footprint");
        spline.kind = AssemblyComponentKind::Spline;
        spline.closed = true;
        const bool turnsRight = ringArea(*best) < 0.0;
        std::vector<Vec2> ring = *best;
        if (turnsRight) std::reverse(ring.begin(), ring.end());
        for (const Vec2& p : ring) spline.points.push_back({p.x, p.y, levels[*ground]});
        spline.tags = {"PCG.Footprint"};
        out.components.push_back(std::move(spline));
    }

    // The front door: the first door of the ground floor with outside on one side, turned to face outward.
    const GameplayData data = gameplayData(project.settings.name, plan, geometry.floors, {});
    for (const GameplayDoor& door : data.doors) {
        if (door.floor != plan.floors[*ground].id || door.kind != "door") continue;
        const bool frontOutside = !door.roomFront.has_value();
        const bool backOutside = !door.roomBack.has_value();
        if (frontOutside == backOutside) continue;
        const Vec2 outward = frontOutside ? door.facing : Vec2{-door.facing.x, -door.facing.y};
        AssemblyComponent marker;
        marker.name = names.component("FrontDoor");
        marker.kind = AssemblyComponentKind::Marker;
        marker.transform.location = door.position;
        marker.transform.rotationZDegrees = turnDegrees(std::atan2(outward.y, outward.x) * 180.0 / kPi);
        marker.tags = {"PCG.FrontDoor"};
        out.components.push_back(std::move(marker));
        break;
    }
    return bestArea;
}

// The tags of the building, for PCG rules and game code to pick buildings by: the building tag, its size by the
// ground floor area inside the footprint (Size.Small, Size.Medium or Size.Large, left out when there is no
// footprint), its number of floors and the style of its interior, when it has one.
std::vector<std::string> buildingTags(const Plan& plan, double footprintArea)
{
    std::vector<std::string> tags{std::string(kTagBuilding)};
    if (footprintArea > 0.0) {
        tags.push_back(footprintArea < kMediumArea ? "Size.Small" : footprintArea < kLargeArea ? "Size.Medium" : "Size.Large");
    }
    tags.push_back("Floors." + std::to_string(plan.floors.size()));
    if (plan.interiorStyle && !plan.interiorStyle->empty()) tags.push_back("Style." + capital(plain(*plan.interiorStyle)));
    return tags;
}

// Rounds every number to a micrometre like the file does, so the assembly made and the assembly read back are equal.
void roundAssembly(ExportAssembly& assembly)
{
    const auto r = [](double v) { return std::round(v * 1e6) / 1e6; };
    const auto vec = [&](Vec3& v) { v = {r(v.x), r(v.y), r(v.z)}; };
    const auto list = [&](std::vector<double>& values) {
        for (double& v : values) v = r(v);
    };
    const auto transform = [&](AssemblyTransform& t) {
        vec(t.location);
        t.rotationZDegrees = r(t.rotationZDegrees);
        if (t.rotation) vec(*t.rotation);
        vec(t.scale);
    };
    for (AssemblyComponent& c : assembly.components) {
        transform(c.transform);
        list(c.customData);
        c.maxDistance = r(c.maxDistance);
        c.minDistance = r(c.minDistance);
        for (AssemblyInstance& i : c.instances) {
            transform(i.transform);
            list(i.customData);
        }
        vec(c.hinge);
        c.openAngle = r(c.openAngle);
        c.intensityLm = r(c.intensityLm);
        for (double& v : c.color) v = r(v);
        c.radius = r(c.radius);
        for (double& v : c.rectSize) v = r(v);
        for (double& v : c.coneAngles) v = r(v);
        c.sourceRadius = r(c.sourceRadius);
        c.softSourceRadius = r(c.softSourceRadius);
        c.sourceLength = r(c.sourceLength);
        for (Vec3& p : c.points) vec(p);
    }
    for (AssemblyGlow& glow : assembly.glow) glow.nits = r(glow.nits);
}

}

// Works out the assembly of an export.
ExportAssembly makeExportAssembly(const ExportReport& report, const ModularKit* kit, const Project& project,
                                  const BuildAssetSource& assets, const LightBudgetPlan* lights)
{
    ExportAssembly assembly;
    assembly.building = exportFileStem(project.settings.name);

    const MaterialFacts facts = readMaterialFacts(report.materialsFile);
    assembly.materials = facts.materials;
    for (const ExportTextureOutput& texture : report.budget.textures) {
        AssemblyTexture t;
        t.file = "Textures/" + texture.file;
        t.hash = isHash40(texture.hash) ? texture.hash : std::string();
        if (t.hash.empty() && !report.texturesFolder.empty()) t.hash = fileSha1(report.texturesFolder / pathFromUtf8(texture.file));
        if (t.hash.empty()) t.hash = sha1Hex("texture|" + texture.file + "|" + std::to_string(texture.bytes));
        assembly.textures.push_back(std::move(t));
    }
    std::sort(assembly.textures.begin(), assembly.textures.end(), [](const AssemblyTexture& a, const AssemblyTexture& b) { return a.file < b.file; });

    Names names;
    const std::map<std::string, WrittenMesh> written = writtenMeshes(report);
    addShell(report, assembly.building, facts, names, assembly);
    addExterior(report, assembly.building, facts, names, assembly);
    if (kit) addKit(report, *kit, facts, names, assembly);
    addPlacedMeshes(report, written, facts, names, assembly);
    addOpenings(report, facts, names, assembly);

    const BuildPlan geometry = makeBuildPlan(project, assets);
    const GameplayData rooms = gameplayData(project.settings.name, project.plan, geometry.floors, {});
    addLights(project.plan, geometry, rooms, lights, facts, names, assembly);
    addDoorRooms(project.plan, rooms, assembly);
    assembly.tags = buildingTags(project.plan, addSiteMarkers(project, geometry, names, assembly));
    const ExportBudget& budget = project.settings.budget;
    if (budget.lights || budget.shadowLights) assembly.budgets = AssemblyBudgets{budget.lights, budget.shadowLights};
    assembly.shadowOverlap = shadowOverlap(assembly);
    roundAssembly(assembly);
    return assembly;
}

// The lights, footprint, front door marker, glow and tags of a building from its build plan, for the native engine.
AssemblyExtras makeAssemblyExtras(const Project& project, const BuildPlan& plan, const std::string& stripMaterialKey,
                                  const LightBudgetPlan* lights)
{
    ExportAssembly out;
    Names names;
    MaterialFacts facts;
    const FloorFootprintScope footprints(project.plan);
    if (!stripMaterialKey.empty()) facts.keyOfSlot["Light_Strip"] = stripMaterialKey;
    const GameplayData rooms = gameplayData(project.settings.name, project.plan, plan.floors, {});
    addLights(project.plan, plan, rooms, lights, facts, names, out);
    out.tags = buildingTags(project.plan, addSiteMarkers(project, plan, names, out));
    out.shadowOverlap = shadowOverlap(out);
    roundAssembly(out);
    AssemblyExtras extras;
    extras.components = std::move(out.components);
    extras.glow = std::move(out.glow);
    extras.tags = std::move(out.tags);
    extras.shadowOverlap = out.shadowOverlap;
    return extras;
}

std::vector<std::string> openingPieceTags(const Plan& plan, const GameplayData& data, std::string_view opening, bool door)
{
    std::vector<std::string> tags{door ? "Plynth.Door" : "Plynth.Window"};
    if (door) addRoomTags(plan, data, opening, tags);
    return tags;
}

int assemblyShadowOverlap(const ExportAssembly& assembly)
{
    return shadowOverlap(assembly);
}

}
