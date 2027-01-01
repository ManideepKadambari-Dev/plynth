#include "native/MeshReduce.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stop_token>
#include <utility>
#include <vector>

using namespace plynth;

namespace {

// Joins a grid of (across + 1) by (up + 1) points, starting at a first point, into triangles seen from outside.
void addGrid(meshreduce::Input& mesh, std::uint32_t first, int across, int up)
{
    const std::uint32_t row = static_cast<std::uint32_t>(across) + 1;
    for (int j = 0; j < up; ++j) {
        for (int i = 0; i < across; ++i) {
            const std::uint32_t a = first + static_cast<std::uint32_t>(j) * row + static_cast<std::uint32_t>(i);
            for (const std::uint32_t index : {a, a + 1, a + row + 1, a, a + row + 1, a + row}) mesh.indices.push_back(index);
        }
    }
}

// A finely divided part of a cylinder, 1 metre high with a radius of 1 metre, with two UV sets, tangents and a colour.
meshreduce::Input curvedPanel(int steps)
{
    meshreduce::Input mesh;
    mesh.uvs.resize(2);
    mesh.colours.resize(1);
    for (int j = 0; j <= steps; ++j) {
        for (int i = 0; i <= steps; ++i) {
            const float angle = static_cast<float>(i) / static_cast<float>(steps);
            const float height = static_cast<float>(j) / static_cast<float>(steps);
            const float s = std::sin(angle);
            const float c = std::cos(angle);
            mesh.positions.push_back({s, -c, height});
            mesh.normals.push_back({s, -c, 0.0f});
            mesh.uvs[0].push_back({angle, height});
            mesh.uvs[1].push_back({0.5f * height, 0.5f * angle});
            mesh.tangents.push_back({c, s, 0.0f, 1.0f});
            mesh.colours[0].push_back({angle, height, 0.0f, 1.0f});
            mesh.parts.push_back(0);
        }
    }
    addGrid(mesh, 0, steps, steps);
    return mesh;
}

// Two flat sheets of 1 by 1 metre that meet at a right angle, each with its own points, normals and part.
meshreduce::Input foldedSheet(int steps)
{
    meshreduce::Input mesh;
    mesh.uvs.resize(1);
    for (int side = 0; side < 2; ++side) {
        const std::uint32_t first = static_cast<std::uint32_t>(mesh.positions.size());
        for (int j = 0; j <= steps; ++j) {
            for (int i = 0; i <= steps; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(steps);
                const float v = static_cast<float>(j) / static_cast<float>(steps);
                // The first sheet lies in the ground plane, the second stands on its edge at x = 1.
                mesh.positions.push_back(side == 0 ? Float3{u, v, 0.0f} : Float3{1.0f, v, u});
                mesh.normals.push_back(side == 0 ? Float3{0.0f, 0.0f, 1.0f} : Float3{-1.0f, 0.0f, 0.0f});
                mesh.uvs[0].push_back({u, v});
                mesh.parts.push_back(static_cast<std::uint32_t>(side));
            }
        }
        addGrid(mesh, first, steps, steps);
    }
    return mesh;
}

double areaOf(const meshreduce::Input& mesh, const std::vector<std::uint32_t>& indices, std::uint32_t part)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        if (mesh.parts[indices[i]] != part) continue;
        const Float3& a = mesh.positions[indices[i]];
        const Float3& b = mesh.positions[indices[i + 1]];
        const Float3& c = mesh.positions[indices[i + 2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        sum += 0.5 * std::sqrt(std::pow(uy * vz - uz * vy, 2) + std::pow(uz * vx - ux * vz, 2) + std::pow(ux * vy - uy * vx, 2));
    }
    return sum;
}

}

TEST_CASE("a finely divided curved panel loses most of its triangles and stays on its surface", "[core][native][reduce]") {
    const meshreduce::Input panel = curvedPanel(100);
    const meshreduce::Limits limits;
    const meshreduce::Output out = meshreduce::reduce(panel, limits);
    REQUIRE(out.reduced);
    CHECK_FALSE(out.stopped);
    CHECK(out.sourceFolds == 0);
    CHECK(out.folds == 0);
    CHECK(out.indices.size() % 3 == 0);
    CHECK(out.indices.size() < panel.indices.size() / 4);
    CHECK(*std::max_element(out.indices.begin(), out.indices.end()) < panel.positions.size());
    CHECK(out.worst <= limits.distance * 1.001);
    CHECK(meshreduce::farthestFrom(panel.positions, out.indices, panel.indices) <= limits.distance * 1.1);
    CHECK(meshreduce::farthestFrom(panel.positions, panel.indices, out.indices) <= limits.distance * 1.2);
}

TEST_CASE("the reducer gives the same result every time and with any number of threads", "[core][native][reduce]") {
    const meshreduce::Input panel = curvedPanel(60);
    const meshreduce::Output one = meshreduce::reduce(panel, {}, 1);
    const meshreduce::Output again = meshreduce::reduce(panel, {}, 1);
    const meshreduce::Output many = meshreduce::reduce(panel, {}, 8);
    REQUIRE(one.reduced);
    CHECK(one.indices == again.indices);
    CHECK(one.indices == many.indices);
    CHECK(one.worst == many.worst);
}

TEST_CASE("open edges, hard edges and the border of two materials keep their line", "[core][native][reduce]") {
    const meshreduce::Input sheet = foldedSheet(30);
    const meshreduce::Output out = meshreduce::reduce(sheet, {});
    REQUIRE(out.reduced);
    CHECK(out.folds <= out.sourceFolds);
    CHECK(out.indices.size() < sheet.indices.size() / 4);
    // Each sheet still covers its square metre.
    CHECK(std::abs(areaOf(sheet, out.indices, 0) - 1.0) < 1e-3);
    CHECK(std::abs(areaOf(sheet, out.indices, 1) - 1.0) < 1e-3);
    // Both sides use the same places on the fold, so no crack opens there.
    std::array<std::set<float>, 2> onFold;
    for (const std::uint32_t index : out.indices) {
        const Float3& p = sheet.positions[index];
        if (p.x == 1.0f && p.z == 0.0f) onFold[sheet.parts[index]].insert(p.y);
    }
    CHECK(onFold[0].size() >= 2);
    CHECK(onFold[0] == onFold[1]);
}

TEST_CASE("a second UV set that does not follow the surface holds the triangles that carry it", "[core][native][reduce]") {
    meshreduce::Input panel = curvedPanel(40);
    const std::size_t smooth = meshreduce::reduce(panel, {}).indices.size();
    for (std::size_t i = 0; i < panel.uvs[1].size(); ++i) {
        // The wave runs up the panel, where it is straight and the reducer would otherwise drop the points.
        const float y = panel.uvs[0][i].y;
        panel.uvs[1][i] = {panel.uvs[0][i].x, y + 0.02f * std::sin(40.0f * y)};
    }
    const meshreduce::Output held = meshreduce::reduce(panel, {});
    const std::size_t kept = held.reduced ? held.indices.size() : panel.indices.size();
    CHECK(kept > smooth);
}

TEST_CASE("a stopped or a broken input is not reduced", "[core][native][reduce]") {
    std::stop_source stop;
    stop.request_stop();
    const meshreduce::Output stopped = meshreduce::reduce(curvedPanel(60), {}, 1, {}, stop.get_token());
    CHECK(stopped.stopped);
    CHECK_FALSE(stopped.reduced);

    meshreduce::Input broken = curvedPanel(10);
    broken.positions[5].x = std::nanf("");
    CHECK_FALSE(meshreduce::reduce(broken, {}).reduced);
    broken = curvedPanel(10);
    broken.indices.back() = 100000;
    CHECK_FALSE(meshreduce::reduce(broken, {}).reduced);
    broken = curvedPanel(10);
    broken.uvs[1].pop_back();
    CHECK_FALSE(meshreduce::reduce(broken, {}).reduced);
    CHECK_FALSE(meshreduce::reduce({}, {}).reduced);
}
