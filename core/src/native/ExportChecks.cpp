#include "ExportChecks.h"

#include "GlbInternal.h"

#include "plynth/core/ProjectFiles.h"

#include <nlohmann/json.hpp>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr double kKitSlack = 0.02;        // metres a piece may start outside its own extent
constexpr double kCollisionReach = 0.05;  // metres a collision shape may reach past its part
constexpr double kCollisionCover = 0.4;   // the share of the part's box its collision must cover

constexpr std::string_view kWrittenId = "fbx_scale";
constexpr std::string_view kWrittenName = "Written files match";

QualityCheckResult answer(std::string_view id, std::string_view name, QualityPhase phase, QualityStatus status, std::string message,
                          std::vector<QualityFinding> findings = {})
{
    QualityCheckResult out;
    out.id = std::string(id);
    out.name = std::string(name);
    out.phase = phase;
    out.status = status;
    out.message = std::move(message);
    if (findings.size() > static_cast<std::size_t>(kMaxQualityFindings)) {
        out.message += " (" + std::to_string(findings.size()) + " findings, the first " + std::to_string(kMaxQualityFindings) + " are listed.)";
        findings.resize(static_cast<std::size_t>(kMaxQualityFindings));
    }
    out.findings = std::move(findings);
    return out;
}

using Corner = std::array<double, 3>;

// A box in space, empty until a point is added.
struct Box {
    Corner low;
    Corner high;

    Box()
    {
        low.fill(std::numeric_limits<double>::max());
        high.fill(std::numeric_limits<double>::lowest());
    }

    void add(const Corner& p)
    {
        for (std::size_t a = 0; a < 3; ++a) {
            low[a] = std::min(low[a], p[a]);
            high[a] = std::max(high[a], p[a]);
        }
    }

    bool empty() const { return low[0] > high[0]; }

    double volume() const { return empty() ? 0.0 : (high[0] - low[0]) * (high[1] - low[1]) * (high[2] - low[2]); }
};

Box boxOf(const std::vector<Float3>& points)
{
    Box box;
    for (const Float3& p : points) box.add({p.x, p.y, p.z});
    return box;
}

// The box round the corners of a box after a matrix.
Box movedBox(const Box& box, const NativeMatrix& m)
{
    Box out;
    if (box.empty()) return out;
    for (int corner = 0; corner < 8; ++corner) {
        out.add(glbi::transformPoint(m, (corner & 1) ? box.high[0] : box.low[0], (corner & 2) ? box.high[1] : box.low[1],
                                     (corner & 4) ? box.high[2] : box.low[2]));
    }
    return out;
}

// Plynth axes to glTF axes: (x, y, z) becomes (x, z, -y).
Box toGltfBox(const Box& box)
{
    Box out;
    if (box.empty()) return out;
    out.add({box.low[0], box.low[2], -box.low[1]});
    out.add({box.high[0], box.high[2], -box.high[1]});
    return out;
}

bool sameBox(const Box& a, const Box& b)
{
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (std::abs(a.low[axis] - b.low[axis]) > kBoundsTolerance || std::abs(a.high[axis] - b.high[axis]) > kBoundsTolerance) return false;
    }
    return true;
}

// Reads the description of a GLB file, without its mesh data. False with why filled when the file is not a whole GLB.
bool readGlbHead(const fs::path& file, Json& description, std::string& why)
{
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(file, ec);
    if (ec) {
        why = "the file is missing";
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    std::uint32_t head[5] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    constexpr std::uint32_t kGlb = 0x46546C67;
    constexpr std::uint32_t kJson = 0x4E4F534A;
    if (!in || head[0] != kGlb || head[4] != kJson) {
        why = "it is not a GLB file";
        return false;
    }
    if (head[2] != size || head[3] > size - sizeof head) {
        why = "it is cut short";
        return false;
    }
    std::string text(head[3], '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    description = Json::parse(text, nullptr, false);
    if (!in || !description.is_object()) {
        why = "its description is not readable";
        return false;
    }
    return true;
}

// The box of a mesh of a GLB in its own frame, from the limits the file gives its points, and how many points it has.
std::optional<std::pair<Box, long long>> glbMeshBox(const Json& glb, std::size_t mesh)
{
    const Json& position = glb.at("meshes").at(mesh).at("primitives").at(0).at("attributes").at("POSITION");
    const Json& points = glb.at("accessors").at(position.get<std::size_t>());
    if (!points.contains("min") || !points.contains("max")) return std::nullopt;
    Box box;
    for (const char* limit : {"min", "max"}) {
        const Json& p = points.at(limit);
        box.add({p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>()});
    }
    return std::make_pair(box, points.at("count").get<long long>());
}

// The label of an object in a finding: its own name, or its mesh's.
std::string labelOf(const NativeScene& scene, const NativeInstance& instance)
{
    if (!instance.object.empty()) return instance.object;
    return instance.mesh < scene.meshes.size() ? scene.meshes[instance.mesh].name : std::string();
}

// Compares one written file with the objects it should hold.
void compareFile(const NativeScene& scene, const std::string& name, const Json& glb, const std::vector<std::size_t>& objects,
                 const std::vector<Box>& meshBoxes, std::vector<QualityFinding>& findings)
{
    const Json& roots = glb.at("scenes").at(0).at("nodes");
    const Json& nodes = glb.at("nodes");
    if (roots.size() != objects.size()) {
        findings.push_back({name, {}, name + " holds " + std::to_string(roots.size()) + " objects, " + std::to_string(objects.size()) + " were written."});
        return;
    }
    for (std::size_t i = 0; i < objects.size(); ++i) {
        if (objects[i] >= scene.instances.size()) continue;
        const NativeInstance& instance = scene.instances[objects[i]];
        const Json& node = nodes.at(roots.at(i).get<std::size_t>());
        std::optional<std::pair<Box, long long>> found;
        NativeMatrix matrix = kNativeIdentity;
        if (node.contains("mesh")) found = glbMeshBox(glb, node.at("mesh").get<std::size_t>());
        if (node.contains("matrix")) {
            for (std::size_t k = 0; k < 16; ++k) matrix[k] = node.at("matrix").at(k).get<double>();
        }
        const Box want = toGltfBox(movedBox(meshBoxes[instance.mesh], instance.transform));
        if (!found || !sameBox(movedBox(found->first, matrix), want)) {
            const std::string object = labelOf(scene, instance);
            findings.push_back({name, instance.id, name + ": " + object + " reads back at another size or place than it has in the scene."});
        }
    }
}

// Compares one mesh file of a link bundle with the scene's mesh. Empty when it is right.
std::string meshFileProblem(const NativeMesh& mesh, const Json& entry, const fs::path& output)
{
    const fs::path file = pathFromUtf8(entry.value("file", std::string()));
    const bool library = entry.contains("library");
    std::string why;
    Json glb;
    if (!readGlbHead(file.is_absolute() ? file : output / file, glb, why)) return "The mesh file of " + mesh.name + " cannot be read back: " + why + ".";
    // A library mesh is a file of the shared library, made and checked when the asset was.
    if (library) return {};
    const std::optional<std::pair<Box, long long>> found = glbMeshBox(glb, 0);
    if (!found || found->second != static_cast<long long>(mesh.positions.size()) || !sameBox(found->first, toGltfBox(boxOf(mesh.positions)))) {
        return "The mesh file of " + mesh.name + " reads back at another size than the mesh has in the scene.";
    }
    return {};
}

}

QualityCheckResult buildCurrentCheck(const ExportBuildState& build)
{
    constexpr std::string_view id = "build_current";
    constexpr std::string_view name = "Build is up to date";
    if (!build.reportFound) {
        return answer(id, name, QualityPhase::Scene, QualityStatus::Fail, "There is no build report. Build the project first.",
                      {QualityFinding{{}, {}, "No build report was found."}});
    }
    if (build.planChanged) {
        return answer(id, name, QualityPhase::Scene, QualityStatus::Fail, "The plan changed since the last build. Build the project again.",
                      {QualityFinding{{}, {}, "The plan is newer than the build."}});
    }
    return answer(id, name, QualityPhase::Scene, QualityStatus::Pass, "The build is up to date.");
}

QualityCheckResult buildCompleteCheck(const ExportBuildState& build)
{
    constexpr std::string_view id = "build_complete";
    constexpr std::string_view name = "Build is complete";
    std::vector<QualityFinding> findings;
    for (const BuildProblem& problem : build.problems) {
        if (problem.severity != BuildSeverity::Error) continue;
        findings.push_back({{}, problem.object, problem.message.empty() ? "The build left something out." : problem.message});
    }
    if (findings.empty()) return answer(id, name, QualityPhase::Scene, QualityStatus::Pass, "The last build had no errors.");
    const std::string count = std::to_string(findings.size()) + (findings.size() == 1 ? " error." : " errors.");
    return answer(id, name, QualityPhase::Scene, QualityStatus::Fail, "The last build had " + count, std::move(findings));
}

void softenNoLibraryChecks(std::vector<QualityCheckResult>& checks)
{
    const auto onlyFindings = [](const QualityCheckResult& c, std::string_view part) {
        return !c.findings.empty() && std::all_of(c.findings.begin(), c.findings.end(), [&](const QualityFinding& f) {
                   return f.message.find(part) != std::string::npos;
               });
    };
    for (QualityCheckResult& c : checks) {
        if (c.status != QualityStatus::Fail) continue;
        if ((c.id == "build_complete" && onlyFindings(c, "No library is set, so the furniture is left out")) ||
            (c.id == "materials" && onlyFindings(c, "so it shows the neutral"))) {
            c.status = QualityStatus::Warning;
        }
    }
}

QualityCheckResult writtenFilesCheck(const NativeScene& scene, const fs::path& folder, const std::map<std::string, std::vector<std::size_t>>& files)
{
    std::vector<Box> boxes(scene.meshes.size());
    tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) { boxes[m] = boxOf(scene.meshes[m].positions); });
    std::vector<QualityFinding> findings;
    for (const auto& [name, objects] : files) {
        std::string why;
        Json glb;
        if (!readGlbHead(folder / pathFromUtf8(name), glb, why)) {
            findings.push_back({name, {}, name + " could not be read back: " + why + "."});
            continue;
        }
        try {
            compareFile(scene, name, glb, objects, boxes, findings);
        } catch (const Json::exception&) {
            findings.push_back({name, {}, name + " could not be read back: its description is not valid."});
        }
    }
    if (!findings.empty()) {
        return answer(kWrittenId, kWrittenName, QualityPhase::File, QualityStatus::Fail, "A written file does not match the scene.", std::move(findings));
    }
    return answer(kWrittenId, kWrittenName, QualityPhase::File, QualityStatus::Pass, "The written files read back with the right size and object count.");
}

QualityCheckResult bundleFilesCheck(const NativeScene& scene, const fs::path& bundleFile, const fs::path& output)
{
    const auto failed = [&](std::vector<QualityFinding> findings) {
        return answer(kWrittenId, kWrittenName, QualityPhase::File, QualityStatus::Fail, "A written file does not match the scene.", std::move(findings));
    };
    std::ifstream in(bundleFile, std::ios::binary);
    const Json bundle = in ? Json::parse(in, nullptr, false) : Json();
    if (!bundle.is_object() || !bundle.contains("meshes") || !bundle["meshes"].is_array()) {
        return failed({QualityFinding{{}, {}, "The link bundle could not be read back."}});
    }
    const Json& meshes = bundle["meshes"];
    if (meshes.size() != scene.meshes.size()) {
        return failed({QualityFinding{{}, {}, "The link bundle holds " + std::to_string(meshes.size()) + " meshes, " + std::to_string(scene.meshes.size()) + " were written."}});
    }
    std::vector<std::string> problems(meshes.size());
    tbb::parallel_for(std::size_t(0), meshes.size(), [&](std::size_t m) {
        try {
            problems[m] = meshFileProblem(scene.meshes[m], meshes[m], output);
        } catch (const Json::exception&) {
            problems[m] = "The mesh file of " + scene.meshes[m].name + " cannot be read back: its description is not valid.";
        }
    });
    std::vector<QualityFinding> findings;
    for (std::size_t m = 0; m < problems.size(); ++m) {
        if (!problems[m].empty()) findings.push_back({scene.meshes[m].name, {}, problems[m]});
    }
    if (!findings.empty()) return failed(std::move(findings));
    return answer(kWrittenId, kWrittenName, QualityPhase::File, QualityStatus::Pass, "The written mesh files read back with the right size.");
}

QualityCheckResult kitCheck(const NativeScene& scene, const ModularKit& kit, const std::vector<std::string>& merged)
{
    constexpr std::string_view id = "kit_file";
    constexpr std::string_view name = "Modular kit";
    const std::set<std::string> joined(merged.begin(), merged.end());
    std::map<std::string, std::vector<const NativeMesh*>> byName;
    for (const NativeMesh& mesh : scene.meshes) byName[mesh.name].push_back(&mesh);
    std::vector<QualityFinding> findings;
    for (const KitPiece& piece : kit.pieces) {
        if (joined.count(piece.id) != 0) continue;
        const auto found = byName.find(piece.mesh);
        const std::size_t count = found == byName.end() ? 0 : found->second.size();
        if (count != 1) {
            findings.push_back({piece.mesh, piece.id, "The kit holds " + piece.mesh + " " + std::to_string(count) + " times."});
            continue;
        }
        const NativeMesh& mesh = *found->second.front();
        // A leaning wall stands past the outline it has at its foot, so it has no extent to compare with.
        Box extent;
        const bool leans = std::any_of(piece.solids.begin(), piece.solids.end(), [](const KitSolid& s) { return !s.outline.slope.empty(); });
        for (const KitSolid& solid : piece.solids) {
            if (leans) break;
            for (const Vec2& p : solid.outline.points) {
                extent.add({p.x, p.y, solid.bottom});
                extent.add({p.x, p.y, solid.height});
            }
        }
        const Box box = boxOf(mesh.positions);
        bool outside = false;
        for (std::size_t a = 0; a < 3 && !extent.empty() && !box.empty(); ++a) {
            outside = outside || box.low[a] < extent.low[a] - kKitSlack || box.low[a] > extent.high[a] + kKitSlack;
        }
        if (outside) findings.push_back({piece.mesh, piece.id, "The lowest corner of " + piece.mesh + " is outside the piece's own extent."});
        if (!piece.collision.empty() && mesh.collision == AssemblyCollision::None) {
            findings.push_back({piece.mesh, piece.id, piece.mesh + " has no collision."});
        }
    }
    if (!findings.empty()) return answer(id, name, QualityPhase::File, QualityStatus::Fail, "The kit's meshes do not match the kit.", std::move(findings));
    return answer(id, name, QualityPhase::File, QualityStatus::Pass, "The export holds every kit piece once, at its own origin, with collision.");
}

QualityCheckResult partCollisionCheck(const NativeScene& scene)
{
    constexpr std::string_view id = "part_collision";
    constexpr std::string_view name = "Part collision";
    std::vector<QualityFinding> findings;
    std::set<std::size_t> done;
    bool any = false;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size() || instance.library || instance.group != "props" || !done.insert(instance.mesh).second) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        any = true;
        // A box is the part's own bounds, so only pieces of their own can miss the shape.
        if (mesh.collision == AssemblyCollision::None || mesh.collision == AssemblyCollision::Box || mesh.hulls.empty()) continue;
        const Box part = boxOf(mesh.positions);
        Box reach;
        for (const std::vector<Float3>& hull : mesh.hulls) {
            for (const Float3& p : hull) reach.add({p.x, p.y, p.z});
        }
        if (part.empty() || reach.empty()) continue;
        bool past = false;
        for (std::size_t a = 0; a < 3; ++a) {
            past = past || reach.low[a] < part.low[a] - kCollisionReach || reach.high[a] > part.high[a] + kCollisionReach;
        }
        if (past) {
            findings.push_back({mesh.name, instance.id, "The collision of " + mesh.name + " reaches outside its mesh."});
        } else if (part.volume() > 0.0 && reach.volume() < kCollisionCover * part.volume()) {
            findings.push_back({mesh.name, instance.id, "The collision of " + mesh.name + " does not match its shape."});
        }
    }
    if (!any) return skippedFileCheck(std::string(id), std::string(name), "There are no part models, so their collision was not checked.");
    if (!findings.empty()) {
        return answer(id, name, QualityPhase::File, QualityStatus::Warning, "The collision of some part models does not match their shape.",
                      std::move(findings));
    }
    return answer(id, name, QualityPhase::File, QualityStatus::Pass,
                  "Every part model has simple collision that matches its shape, or none where it is walked through.");
}

QualityCheckResult skippedFileCheck(std::string id, std::string name, std::string message)
{
    return answer(id, name, QualityPhase::File, QualityStatus::Skipped, std::move(message));
}

}
