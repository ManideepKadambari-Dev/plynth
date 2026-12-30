#include "LibraryCollision.h"

#include "CollisionRules.h"
#include "MeshShapes.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <set>
#include <tuple>

namespace plynth::nativecollision {

namespace {

enum class Shape { Own, None, Box, Hull, Follow, Slope };

// What one mesh is to get, and the placements that want it so.
struct Job {
    std::size_t mesh = 0;
    Shape shape = Shape::Box;
    std::vector<Float3> slope;
    std::vector<std::size_t> instances;
    bool besideOpening = false; // a door or window shows the same mesh and keeps it as it is
};

// The name a mesh of the shared library takes for a shape. Furniture and an asset's own shapes keep the plain name, so the
// same asset with another collision is another mesh in the engine.
std::string suffixOf(Shape shape)
{
    switch (shape) {
    case Shape::Own:
    case Shape::Box: return {};
    case Shape::None: return "_Open";
    case Shape::Hull: return "_Hull";
    case Shape::Follow: return "_Fitted";
    case Shape::Slope: return "_Slope";
    }
    return {};
}

// World points in the frame of a mesh placed by a matrix, rounded so equal stairs share a mesh. Empty when the matrix is flat.
std::vector<Float3> inMeshFrame(const NativeMatrix& m, const std::vector<Vec3>& points)
{
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::fabs(det) < 1e-12) return {};
    std::vector<Float3> out;
    for (const Vec3& p : points) {
        const double x = p.x - m[12], y = p.y - m[13], z = p.z - m[14];
        const std::array<double, 3> q{((e * i - f * h) * x + (c * h - b * i) * y + (b * f - c * e) * z) / det,
                                      ((f * g - d * i) * x + (a * i - c * g) * y + (c * d - a * f) * z) / det,
                                      ((d * h - e * g) * x + (b * g - a * h) * y + (a * e - b * d) * z) / det};
        std::array<float, 3> r{};
        // Adding zero turns a negative zero into a plain one, which would hash apart.
        for (std::size_t k = 0; k < 3; ++k) r[k] = static_cast<float>(std::round(q[k] * 1e4) / 1e4 + 0.0);
        out.push_back({r[0], r[1], r[2]});
    }
    return out;
}

// Puts the collision of a job on its mesh and hashes it again.
void apply(NativeMesh& mesh, const Job& job)
{
    switch (job.shape) {
    case Shape::Own: break;
    case Shape::None:
    case Shape::Box: mesh.hulls.clear(); break;
    case Shape::Hull: {
        mesh.hulls.clear();
        std::vector<Float3> hull = hullShape(mesh);
        if (!hull.empty()) mesh.hulls.push_back(std::move(hull));
        break;
    }
    case Shape::Follow: mesh.hulls = followShapes(mesh); break;
    case Shape::Slope: mesh.hulls = {job.slope}; break;
    }
    if (!mesh.hulls.empty()) mesh.collision = AssemblyCollision::Ucx;
    else if (job.shape == Shape::Own || job.shape == Shape::None) mesh.collision = AssemblyCollision::None;
    else mesh.collision = AssemblyCollision::Box;
    const std::string suffix = suffixOf(job.shape);
    mesh.name += suffix.empty() && job.besideOpening ? std::string("_Solid") : suffix;
    setMeshHash(mesh);
    // Two stairs of one asset can climb different heights, so the name tells their slopes apart.
    if (job.shape == Shape::Slope) mesh.name += "_" + mesh.hash.substr(0, 6);
}

// Leaves one mesh of each content: a later copy goes and its placements move to the first.
void joinEqualMeshes(NativeScene& scene, std::size_t from)
{
    for (std::size_t at = scene.meshes.size(); at-- > from;) {
        std::size_t same = at;
        for (std::size_t i = 0; i < at && same == at; ++i) {
            if (scene.meshes[i].hash == scene.meshes[at].hash) same = i;
        }
        if (same == at) continue;
        for (NativeInstance& instance : scene.instances) {
            if (instance.mesh == at) instance.mesh = same;
            else if (instance.mesh > at) --instance.mesh;
        }
        scene.meshes.erase(scene.meshes.begin() + static_cast<std::ptrdiff_t>(at));
    }
}

}

bool hasAssetStair(const NativeScene& scene, const Id& floor, const Id& stair)
{
    return std::any_of(scene.instances.begin(), scene.instances.end(), [&](const NativeInstance& i) {
        return i.library && i.kind == "stair" && i.id == stair && i.floor == floor;
    });
}

int setLibraryCollision(NativeScene& scene, const StairSlopes& slopes)
{
    // How many shapes each asset brought, over all its meshes.
    std::map<std::pair<std::string, std::string>, std::size_t> brought;
    std::set<std::tuple<std::string, std::string, std::size_t>> counted;
    for (const NativeInstance& instance : scene.instances) {
        if (!instance.library || instance.mesh >= scene.meshes.size()) continue;
        const NativeLibrarySource& source = *instance.library;
        if (!counted.insert({source.asset, source.variant, instance.mesh}).second) continue;
        brought[{source.asset, source.variant}] += scene.meshes[instance.mesh].hulls.size();
    }

    std::vector<Job> jobs;
    std::map<std::pair<std::size_t, std::pair<Shape, std::vector<std::array<float, 3>>>>, std::size_t> known;
    std::set<std::pair<Id, Id>> sloped;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& instance = scene.instances[i];
        if (instance.kind == "door" || instance.kind == "window" || instance.kind == "far") continue;
        if (instance.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        if (mesh.collision != AssemblyCollision::None || mesh.positions.empty()) continue;

        const std::size_t own = instance.library ? brought[{instance.library->asset, instance.library->variant}] : mesh.hulls.size();
        Job job;
        job.mesh = instance.mesh;
        if (instance.kind == "stair") {
            // One shape round a whole stair cannot be climbed, so only an author who drew several is followed.
            const std::pair<Id, Id> stair{instance.floor, instance.id};
            const auto slope = slopes.find(stair);
            if (own >= 2) {
                job.shape = Shape::Own;
            } else if (slope == slopes.end()) {
                job.shape = Shape::Follow;
            } else if (!sloped.insert(stair).second) {
                job.shape = Shape::None;
            } else {
                job.slope = inMeshFrame(instance.transform, slope->second);
                job.shape = job.slope.empty() ? Shape::Follow : Shape::Slope;
            }
        } else if (own > 0) {
            job.shape = Shape::Own;
        } else {
            const CollisionRule* rule = findCollisionRule(instance.kind);
            const AssetCollision asset = rule ? rule->asset : AssetCollision::Follow;
            job.shape = asset == AssetCollision::Box ? Shape::Box : asset == AssetCollision::Hull ? Shape::Hull : Shape::Follow;
        }
        std::vector<std::array<float, 3>> key;
        for (const Float3& p : job.slope) key.push_back({p.x, p.y, p.z});
        const auto [found, fresh] = known.emplace(std::make_pair(job.mesh, std::make_pair(job.shape, std::move(key))), jobs.size());
        if (fresh) jobs.push_back(std::move(job));
        jobs[found->second].instances.push_back(i);
    }

    // The first job of a mesh changes it where it is; every other one gets a copy, and so does each one of a mesh a door or
    // window shows.
    std::set<std::size_t> openings;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind == "door" || instance.kind == "window") openings.insert(instance.mesh);
    }
    const std::size_t before = scene.meshes.size();
    std::set<std::size_t> taken = openings;
    for (Job& job : jobs) {
        job.besideOpening = openings.count(job.mesh) != 0;
        if (taken.insert(job.mesh).second) continue;
        NativeMesh copy = scene.meshes[job.mesh];
        job.mesh = scene.meshes.size();
        scene.meshes.push_back(std::move(copy));
        for (const std::size_t i : job.instances) scene.instances[i].mesh = job.mesh;
    }
    tbb::parallel_for(std::size_t(0), jobs.size(), [&](std::size_t j) { apply(scene.meshes[jobs[j].mesh], jobs[j]); });
    const int made = static_cast<int>(std::count_if(jobs.begin(), jobs.end(), [&](const Job& job) {
        return scene.meshes[job.mesh].collision != AssemblyCollision::None;
    }));
    joinEqualMeshes(scene, before);
    return made;
}

}
