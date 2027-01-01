#pragma once

#include "native/steps/StepKit.h"

#include <plynth/core/native/NativeBuild.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <map>
#include <sstream>
#include <set>
#include <string>
#include <vector>

namespace plynth::test {

// A closed box as a mesh of 12 triangles with corners of their own, facing outward.
inline NativeMesh boxMesh(Vec3 lo, Vec3 hi, const std::string& slot) {
    nativekit::Soup soup;
    const Vec3 c[8] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z},
                       {lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}};
    const int faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& f : faces) {
        soup.quad(c[f[0]], c[f[1]], c[f[2]], c[f[3]], slot);
    }
    return soup.take("box");
}

// The volume a closed mesh holds.
inline double meshVolume(const NativeMesh& mesh) {
    double total = 0.0;
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        const Vec3 a = nativekit::toVec(mesh.positions[mesh.indices[k]]);
        const Vec3 b = nativekit::toVec(mesh.positions[mesh.indices[k + 1]]);
        const Vec3 d = nativekit::toVec(mesh.positions[mesh.indices[k + 2]]);
        total += nativekit::dot(a, nativekit::cross(b, d)) / 6.0;
    }
    return total;
}

// True when every edge, with corners joined by position, has exactly two triangles.
inline bool meshIsClosed(const NativeMesh& mesh) {
    std::map<std::tuple<long long, long long, long long>, int> ids;
    auto id = [&](const Float3& p) {
        const auto key = std::make_tuple(std::llround(p.x * 1e4), std::llround(p.y * 1e4), std::llround(p.z * 1e4));
        return ids.emplace(key, static_cast<int>(ids.size())).first->second;
    };
    std::map<std::pair<int, int>, int> edges;
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        int v[3];
        for (int c = 0; c < 3; ++c) {
            v[c] = id(mesh.positions[mesh.indices[k + c]]);
        }
        for (int c = 0; c < 3; ++c) {
            ++edges[{std::min(v[c], v[(c + 1) % 3]), std::max(v[c], v[(c + 1) % 3])}];
        }
    }
    for (const auto& [edge, n] : edges) {
        if (n != 2) {
            return false;
        }
    }
    return true;
}

// The edges of a mesh that do not have two faces, one a line, for a failed check.
inline std::string openEdges(const NativeMesh& mesh) {
    std::map<std::tuple<long long, long long, long long>, int> ids;
    std::vector<Float3> places;
    auto id = [&](const Float3& p) {
        const auto key = std::make_tuple(std::llround(p.x * 1e4), std::llround(p.y * 1e4), std::llround(p.z * 1e4));
        const auto [at, fresh] = ids.emplace(key, static_cast<int>(ids.size()));
        if (fresh) places.push_back(p);
        return at->second;
    };
    std::map<std::pair<int, int>, int> edges;
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        const int v[3] = {id(mesh.positions[mesh.indices[k]]), id(mesh.positions[mesh.indices[k + 1]]), id(mesh.positions[mesh.indices[k + 2]])};
        for (int c = 0; c < 3; ++c) ++edges[{std::min(v[c], v[(c + 1) % 3]), std::max(v[c], v[(c + 1) % 3])}];
    }
    std::ostringstream text;
    const auto say = [&](int i) { text << "(" << places[static_cast<std::size_t>(i)].x << " " << places[static_cast<std::size_t>(i)].y << " " << places[static_cast<std::size_t>(i)].z << ")"; };
    for (const auto& [edge, n] : edges) {
        if (n == 2) continue;
        say(edge.first);
        text << " to ";
        say(edge.second);
        text << " has " << n << "\n";
    }
    return text.str();
}

// Runs the Build phase step with an id on a context.
inline Status runStep(std::string_view id, NativeBuildContext& context, NativePhase phase = NativePhase::Build) {
    for (const NativeStep* step : nativeSteps(phase)) {
        if (step->id() == id) {
            return step->run(context);
        }
    }
    return fail(ErrorCode::NotFound, "no such step");
}

// A plan with one floor and one wall opening 1 m wide and 2.1 m high in a wall along X at y = 0, 0.2 m thick.
inline BuildPlan openingPlan() {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    OpeningBuild o;
    o.id = "o1";
    o.wall = "w1";
    o.type = OpeningType::Door;
    o.width = 1.0;
    o.height = 2.1;
    o.thickness = 0.2;
    o.centre = {2.0, 0.0};
    o.tangent = {1.0, 0.0};
    o.right = {0.0, -1.0};
    o.outline = {{-0.5, 0.0}, {0.5, 0.0}, {0.5, 2.1}, {-0.5, 2.1}};
    o.innerOutline = {{-0.45, 0.0}, {0.45, 0.0}, {0.45, 2.05}, {-0.45, 2.05}};
    for (const Vec2& p : o.outline) {
        o.cutter.right.push_back({2.0 + p.x, -0.15, p.y == 0.0 ? -0.05 : p.y});
        o.cutter.left.push_back({2.0 + p.x, 0.15, p.y == 0.0 ? -0.05 : p.y});
    }
    floor.openings.push_back(o);
    plan.floors.push_back(floor);
    FloorMaterials materials;
    materials.floor = "f1";
    OpeningMaterialIds ids;
    ids.opening = "o1";
    ids.revealSlot = "Reveal";
    ids.thresholdSlot = "Threshold";
    ids.frameSlot = "Frame";
    ids.doorSlot = "Door";
    ids.glassSlot = "Glass";
    ids.handleSlot = "Handle";
    materials.openings.push_back(ids);
    plan.floorMaterials.push_back(materials);
    return plan;
}

}
