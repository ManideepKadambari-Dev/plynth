#include "ExportState.h"

#include "plynth/core/native/NativeBuild.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <set>
#include <vector>

namespace plynth {

namespace {

// A box must be at least this full to stand in for a piece. A straight strip fills its box; one that runs round a room or
// a doorway leaves it nearly empty, and its box would close the room.
constexpr double kFullEnough = 0.5;

// The boxes that stand in for a mesh: one for each separate piece that fills its box. A piece that does not is left out.
std::vector<std::vector<Float3>> pieceBoxes(const NativeMesh& mesh)
{
    // Corners at the same place are one point, so faces that only share a place still count as joined.
    std::map<std::array<long long, 3>, std::uint32_t> places;
    std::vector<std::uint32_t> pointOf(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3& p = mesh.positions[i];
        const std::array<long long, 3> key{std::llround(p.x * 1e4), std::llround(p.y * 1e4), std::llround(p.z * 1e4)};
        pointOf[i] = places.emplace(key, static_cast<std::uint32_t>(places.size())).first->second;
    }
    std::vector<std::uint32_t> parent(places.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto rootOf = [&](std::uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    const std::size_t corners = mesh.indices.size() / 3 * 3;
    for (std::size_t t = 0; t < corners; t += 3) {
        const std::uint32_t a = rootOf(pointOf[mesh.indices[t]]);
        parent[rootOf(pointOf[mesh.indices[t + 1]])] = a;
        parent[rootOf(pointOf[mesh.indices[t + 2]])] = a;
    }

    struct Piece {
        std::array<double, 3> low{1e300, 1e300, 1e300};
        std::array<double, 3> high{-1e300, -1e300, -1e300};
        double volume = 0.0;
    };
    const auto at = [&](std::size_t corner) {
        const Float3& p = mesh.positions[mesh.indices[corner]];
        return std::array<double, 3>{p.x, p.y, p.z};
    };
    std::map<std::uint32_t, Piece> pieces;
    for (std::size_t c = 0; c < corners; ++c) {
        Piece& piece = pieces[rootOf(pointOf[mesh.indices[c]])];
        const std::array<double, 3> p = at(c);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            piece.low[axis] = std::min(piece.low[axis], p[axis]);
            piece.high[axis] = std::max(piece.high[axis], p[axis]);
        }
    }
    // The volume is measured from the middle of the box, so a missing back face costs only its own share.
    for (std::size_t t = 0; t < corners; t += 3) {
        Piece& piece = pieces[rootOf(pointOf[mesh.indices[t]])];
        std::array<std::array<double, 3>, 3> v{at(t), at(t + 1), at(t + 2)};
        for (auto& corner : v) {
            for (std::size_t axis = 0; axis < 3; ++axis) corner[axis] -= (piece.low[axis] + piece.high[axis]) / 2.0;
        }
        piece.volume += (v[0][0] * (v[1][1] * v[2][2] - v[1][2] * v[2][1]) - v[0][1] * (v[1][0] * v[2][2] - v[1][2] * v[2][0]) +
                         v[0][2] * (v[1][0] * v[2][1] - v[1][1] * v[2][0])) / 6.0;
    }

    std::vector<std::vector<Float3>> boxes;
    for (const auto& [root, piece] : pieces) {
        const double box = (piece.high[0] - piece.low[0]) * (piece.high[1] - piece.low[1]) * (piece.high[2] - piece.low[2]);
        if (box <= 1e-9 || std::abs(piece.volume) < kFullEnough * box) continue;
        std::vector<Float3> hull;
        for (const double z : {piece.low[2], piece.high[2]}) {
            for (const double y : {piece.low[1], piece.high[1]}) {
                for (const double x : {piece.low[0], piece.high[0]}) {
                    hull.push_back(Float3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
                }
            }
        }
        boxes.push_back(std::move(hull));
    }
    return boxes;
}

// For an engine link: every building mesh that has no collision after the build gets boxes, one for each separate piece
// that fills its box, so nothing solid a player can reach is a ghost. A strip that runs round a room, such as skirting or
// a door casing, gets none: the wall behind it stops the player, and a box round it would close the room. Door and window
// frames and the far version keep none for the same reason. A door leaf or window sash always gets one box, since it
// closes its opening on purpose and swings out of the way on its hinge.
class BoxPartsStep : public NativeStep {
public:
    std::string_view id() const override { return "box_parts"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 40; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        NativeScene& scene = context.scene;
        std::set<std::size_t> moving;
        std::set<std::size_t> placed;
        std::set<std::size_t> leaves;
        for (const NativeInstance& inst : scene.instances) {
            if (inst.mesh >= scene.meshes.size()) continue;
            placed.insert(inst.mesh);
            if (inst.opening) leaves.insert(inst.mesh);
            const bool frame = (inst.kind == "door" || inst.kind == "window") && !inst.opening;
            if (frame || inst.kind == "far" || inst.library) moving.insert(inst.mesh);
        }
        std::vector<std::size_t> boxed;
        for (const std::size_t m : placed) {
            NativeMesh& mesh = scene.meshes[m];
            if (moving.count(m) != 0 || mesh.collision != AssemblyCollision::None || mesh.positions.empty()) continue;
            if (leaves.count(m) != 0) {
                mesh.collision = mesh.hulls.empty() ? AssemblyCollision::Box : AssemblyCollision::Convex;
            } else {
                if (mesh.hulls.empty()) mesh.hulls = pieceBoxes(mesh);
                if (mesh.hulls.empty()) continue;
                mesh.collision = AssemblyCollision::Ucx;
            }
            boxed.push_back(m);
        }
        tbb::parallel_for(std::size_t(0), boxed.size(), [&](std::size_t i) { setMeshHash(scene.meshes[boxed[i]]); });
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<BoxPartsStep>());

}

}
