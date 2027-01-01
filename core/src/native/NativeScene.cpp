#include "plynth/core/native/NativeScene.h"

#include "steps/InteriorFloors.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace plynth {

namespace {

constexpr double kPi = 3.14159265358979323846;

// The mesh name without its SM_ prefix.
std::string withoutPrefix(const std::string& name)
{
    return name.rfind("SM_", 0) == 0 ? name.substr(3) : name;
}

// The matrix as an assembly transform: location, yaw, tilt when there is one, and scale.
AssemblyTransform transformOf(const NativeMatrix& m)
{
    AssemblyTransform t;
    t.location = {m[12], m[13], m[14]};
    Vec3 sc{std::hypot(m[0], m[1], m[2]), std::hypot(m[4], m[5], m[6]), std::hypot(m[8], m[9], m[10])};
    const double det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]);
    if (det < 0.0) sc.x = -sc.x;
    t.scale = sc;
    const double sx = sc.x != 0.0 ? sc.x : 1.0;
    const double r00 = m[0] / sx;
    const double r10 = m[1] / sx;
    const double r20 = m[2] / sx;
    const double r21 = sc.y != 0.0 ? m[6] / sc.y : 0.0;
    const double r22 = sc.z != 0.0 ? m[10] / sc.z : 1.0;
    const double yaw = std::atan2(r10, r00) * 180.0 / kPi;
    const double pitch = std::asin(std::clamp(-r20, -1.0, 1.0)) * 180.0 / kPi;
    const double roll = std::atan2(r21, r22) * 180.0 / kPi;
    t.rotationZDegrees = yaw;
    if (std::fabs(pitch) > 1e-6 || std::fabs(roll) > 1e-6) t.rotation = Vec3{roll, pitch, yaw};
    return t;
}

}

// The matrix of an assembly transform.
NativeMatrix nativeMatrix(const AssemblyTransform& transform)
{
    const double roll = (transform.rotation ? transform.rotation->x : 0.0) * kPi / 180.0;
    const double pitch = (transform.rotation ? transform.rotation->y : 0.0) * kPi / 180.0;
    const double yaw = (transform.rotation ? transform.rotation->z : transform.rotationZDegrees) * kPi / 180.0;
    const double ca = std::cos(roll), sa = std::sin(roll);
    const double cb = std::cos(pitch), sb = std::sin(pitch);
    const double cc = std::cos(yaw), sc = std::sin(yaw);
    const double r[3][3] = {{cc * cb, cc * sb * sa - sc * ca, cc * sb * ca + sc * sa},
                            {sc * cb, sc * sb * sa + cc * ca, sc * sb * ca - cc * sa},
                            {-sb, cb * sa, cb * ca}};
    const double s[3] = {transform.scale.x, transform.scale.y, transform.scale.z};
    NativeMatrix m = kNativeIdentity;
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) m[static_cast<std::size_t>(col * 4 + row)] = r[row][col] * s[col];
    }
    m[12] = transform.location.x;
    m[13] = transform.location.y;
    m[14] = transform.location.z;
    return m;
}

// The index of the mesh with that hash.
std::optional<std::size_t> findSceneMesh(const NativeScene& scene, std::string_view hash)
{
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        if (scene.meshes[i].hash == hash) return i;
    }
    return std::nullopt;
}

// Adds a mesh once by hash.
std::size_t addSceneMesh(NativeScene& scene, NativeMesh mesh)
{
    if (const auto found = findSceneMesh(scene, mesh.hash)) return *found;
    scene.meshes.push_back(std::move(mesh));
    return scene.meshes.size() - 1;
}

// The triangles drawn.
long long sceneTriangles(const NativeScene& scene)
{
    long long total = 0;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh < scene.meshes.size()) total += meshTriangles(scene.meshes[instance.mesh]);
    }
    return total;
}

// The engine neutral assembly of a scene.
ExportAssembly nativeSceneToAssembly(const NativeScene& scene, const std::function<std::string(const NativeMesh&)>& meshFile)
{
    ExportAssembly out;
    out.building = scene.building;
    out.tags = scene.tags;
    out.glow = scene.glow;

    // How each mesh is used, by its first instance.
    std::vector<int> firstUse(scene.meshes.size(), -1);
    std::vector<int> uses(scene.meshes.size(), 0);
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const std::size_t m = scene.instances[i].mesh;
        if (m >= scene.meshes.size()) continue;
        // The far version is not a component of the Blueprint; the link sends it on its own.
        if (scene.instances[i].group == "far") continue;
        if (firstUse[m] < 0) firstUse[m] = static_cast<int>(i);
        ++uses[m];
    }

    std::vector<std::string> meshId(scene.meshes.size());
    std::set<std::string> usedIds;
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        if (firstUse[m] < 0) continue;
        const NativeMesh& mesh = scene.meshes[m];
        const NativeInstance& first = scene.instances[static_cast<std::size_t>(firstUse[m])];
        AssemblyMesh entry;
        const std::string plain = withoutPrefix(mesh.name);
        const std::string shortHash = mesh.hash.substr(0, 6);
        if (first.kind == "kit") {
            // A kit piece of the shared kit folder: "Wall_300x300x20_a1b2c3d4e5f6" is a Wall piece.
            entry.role = AssemblyMeshRole::Kit;
            entry.id = "kit:" + first.id;
            entry.folder = "Kit/" + first.id.substr(0, first.id.find('_'));
        } else if (first.group == "exterior") {
            entry.role = AssemblyMeshRole::Exterior;
            entry.id = "exterior_" + plain;
            entry.folder = "Meshes/Shell";
        } else if (first.opening || (first.group == "openings" && !first.library)) {
            entry.role = AssemblyMeshRole::Opening;
            entry.id = "opening_" + plain;
            entry.folder = "Meshes/Openings";
        } else if (first.group == "far") {
            entry.role = AssemblyMeshRole::Far;
            entry.id = "far_" + plain;
            entry.folder = "Meshes/Shell";
        } else if (first.library) {
            entry.role = AssemblyMeshRole::Library;
            entry.id = "library:" + first.library->asset + (first.library->variant.empty() ? "" : ":" + first.library->variant);
            entry.folder = "Library";
        } else if (first.group == "props") {
            entry.role = AssemblyMeshRole::Part;
            entry.id = "part_" + first.kind + "_" + shortHash;
            entry.folder = "Meshes/Parts";
        } else {
            entry.role = AssemblyMeshRole::Shell;
            entry.id = "shell_" + plain;
            entry.folder = "Meshes/Shell";
        }
        if (!usedIds.insert(entry.id).second) {
            entry.id += "_" + shortHash;
            usedIds.insert(entry.id);
        }
        meshId[m] = entry.id;
        entry.file = meshFile ? meshFile(mesh) : std::string();
        entry.asset = mesh.name;
        entry.hash = mesh.hash;
        entry.translucent = mesh.translucent;
        entry.slotNames = meshSlotNames(mesh);
        entry.collision = mesh.collision;
        out.meshes.push_back(std::move(entry));
    }

    for (const NativeMaterial& material : scene.materials) out.materials.push_back({material.key, material.hash, true});

    std::set<std::string> names;
    const auto uniqueName = [&](std::string name) {
        std::string candidate = name;
        for (int n = 2; !names.insert(candidate).second; ++n) candidate = name + "_" + std::to_string(n);
        return candidate;
    };
    const auto componentName = [&](const AssemblyMesh& mesh, const NativeInstance& first) {
        switch (mesh.role) {
        case AssemblyMeshRole::Part: return "Part_" + mesh.hash.substr(0, 6) + "_0";
        case AssemblyMeshRole::Library:
            return "Lib_" + first.library->asset + "_" + (first.library->variant.empty() ? std::string("0") : first.library->variant);
        default: break;
        }
        std::string rest = withoutPrefix(mesh.asset);
        if (!scene.building.empty() && rest.rfind(scene.building, 0) == 0) rest = rest.substr(scene.building.size());
        while (!rest.empty() && rest.front() == '_') rest.erase(rest.begin());
        if (rest.rfind("Shell_", 0) == 0) rest = rest.substr(6);
        return "Shell_" + (rest.empty() ? std::string("Main") : rest);
    };

    // Door and window instances first as their own components; the other instances of a mesh share one component.
    // Placements share a component only when they show the same materials, belong to the same group with the same tags and
    // are drawn over the same distances, so one copy never takes the look, the sorting or the distances of another.
    std::map<std::pair<std::size_t, std::vector<std::string>>, std::vector<std::size_t>> placed;
    const auto sameness = [](const NativeInstance& instance) {
        std::vector<std::string> words{instance.group, std::to_string(instance.minDistance), std::to_string(instance.maxDistance)};
        words.insert(words.end(), instance.materials.begin(), instance.materials.end());
        words.push_back("\n");
        words.insert(words.end(), instance.tags.begin(), instance.tags.end());
        return words;
    };
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& instance = scene.instances[i];
        if (instance.mesh >= scene.meshes.size()) continue;
        if (instance.opening || instance.group == "far") continue;
        placed[{instance.mesh, sameness(instance)}].push_back(i);
    }
    std::map<std::string, int> kitSets;
    for (const auto& [key, list] : placed) {
        const std::size_t m = key.first;
        const NativeInstance& first = scene.instances[list.front()];
        const AssemblyMesh* entry = nullptr;
        for (const AssemblyMesh& e : out.meshes) {
            if (e.id == meshId[m]) entry = &e;
        }
        if (!entry) continue;
        AssemblyComponent component;
        // A repeated piece of an inside sent floor by floor is named after its floor, so a change on one floor renames nothing
        // on another.
        const std::string floorTag = nativefloors::floorTagOf(first);
        const std::string floor = floorTag.empty() ? std::string() : floorTag.substr(nativefloors::kFloorTag.size());
        const bool repeats = entry->role == AssemblyMeshRole::Part || entry->role == AssemblyMeshRole::Library;
        if (entry->role == AssemblyMeshRole::Kit) {
            component.name = uniqueName("Kit_" + first.id + "_" + (floor.empty() ? std::to_string(kitSets[first.id]++) : floor));
        } else {
            component.name = uniqueName(componentName(*entry, first) + (repeats && !floor.empty() ? "_" + floor : std::string()));
        }
        component.group = first.group;
        component.tags = first.tags;
        component.mesh = entry->id;
        component.materials = first.materials;
        component.maxDistance = first.maxDistance;
        component.minDistance = first.minDistance;
        if (list.size() == 1) {
            component.kind = AssemblyComponentKind::Mesh;
            component.transform = transformOf(first.transform);
            component.customData = first.customData;
        } else {
            component.kind = AssemblyComponentKind::Instanced;
            for (const std::size_t i : list) {
                AssemblyInstance placedInstance;
                placedInstance.transform = transformOf(scene.instances[i].transform);
                placedInstance.customData = scene.instances[i].customData;
                component.instances.push_back(std::move(placedInstance));
            }
        }
        out.components.push_back(std::move(component));
    }
    for (const NativeInstance& instance : scene.instances) {
        if (!instance.opening || instance.mesh >= scene.meshes.size() || meshId[instance.mesh].empty()) continue;
        AssemblyComponent component;
        component.kind = instance.opening->door ? AssemblyComponentKind::Door : AssemblyComponentKind::Window;
        component.name = uniqueName((instance.opening->door ? "Door_" : "Window_") + instance.opening->opening);
        component.group = "openings";
        component.tags = instance.tags;
        component.opening = instance.opening->opening;
        component.leafMesh = meshId[instance.mesh];
        component.hinge = instance.opening->hinge;
        component.openAngle = instance.opening->openAngle;
        component.transform = transformOf(instance.transform);
        component.materials = instance.materials;
        out.components.push_back(std::move(component));
    }
    for (const AssemblyComponent& other : scene.others) out.components.push_back(other);
    out.shadowOverlap = assemblyShadowOverlap(out);
    return out;
}

}
