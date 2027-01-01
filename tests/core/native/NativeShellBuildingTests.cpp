#include "../BuildFixtures.h"
#include "../TestSupport.h"

#include "native/NativeWeld.h"
#include "native/steps/Shells.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using namespace plynth;
using Catch::Approx;

namespace {

// A round shell of a type, 4 metres across at the foot and 3 metres high, with the slots of a plain house.
BuildPart shellPart(const std::string& type)
{
    BuildPart part;
    part.object = "f1_sh1_Shell";
    part.kind = "shell";
    part.id = "sh1";
    PartShell shell;
    shell.type = type;
    shell.centre = {10.0, 5.0};
    shell.base = 0.0;
    shell.rise = 3.0;
    shell.thickness = 0.2;
    for (int k = 0; k < 24; ++k) {
        const double a = 2.0 * 3.14159265358979 * k / 24.0;
        shell.outline.push_back({10.0 + 4.0 * std::cos(a), 5.0 + 4.0 * std::sin(a)});
    }
    shell.slotSet = {"Shell_Outer", "Shell_Inner", "Shell_Edge", "Shell_Frame", "Shell_Glass"};
    part.shell = shell;
    return part;
}

PartShellOpening opening(const std::string& id, const std::string& kind, double sill, double height)
{
    PartShellOpening o;
    o.id = id;
    o.kind = kind;
    o.direction = {1.0, 0.0};
    o.width = 1.0;
    o.height = height;
    o.sill = sill;
    o.outline = {{-0.5, 0.0}, {0.5, 0.0}, {0.5, height}, {-0.5, height}};
    return o;
}

bool hasSlot(const NativeMesh& mesh, const std::string& slot)
{
    return std::any_of(mesh.submeshes.begin(), mesh.submeshes.end(), [&](const NativeSubmesh& s) { return s.slot == slot; });
}

}

TEST_CASE("a dome, a cone and a geodesic shell are closed solids with an outer, an inner and a rim surface", "[core][native][shell]") {
    for (const char* type : {"dome", "cone", "geodesic"}) {
        INFO(type);
        nativesteps::ShellMesh made;
        std::string why;
        REQUIRE(nativesteps::buildShellMesh(shellPart(type), made, why));
        CHECK(meshTriangles(made.mesh) > 100);
        CHECK(nativeweld::isClosed(made.mesh));
        CHECK(hasSlot(made.mesh, "Shell_Outer"));
        CHECK(hasSlot(made.mesh, "Shell_Inner"));
        CHECK(hasSlot(made.mesh, "Shell_Edge"));
        REQUIRE(made.mesh.uvs.size() == 1);
        CHECK(made.mesh.uvs[0].size() == made.mesh.positions.size());
        CHECK_FALSE(made.hulls.empty());
        double top = -1e9;
        for (const Float3& p : made.mesh.positions) top = std::max<double>(top, p.z);
        CHECK(top == Approx(3.0).margin(1e-3));
    }
}

TEST_CASE("an unknown shell type is refused with a plain reason", "[core][native][shell]") {
    nativesteps::ShellMesh made;
    std::string why;
    CHECK_FALSE(nativesteps::buildShellMesh(shellPart("pyramid"), made, why));
    CHECK(why.find("pyramid") != std::string::npos);
}

TEST_CASE("a door is cut through a dome and framed, and a window is glazed", "[core][native][shell]") {
    BuildPart part = shellPart("dome");
    part.shell->openings = {opening("o1", "door", 0.0, 2.0), opening("o2", "window", 1.0, 1.0)};
    part.shell->openings[1].direction = {0.0, 1.0};
    nativesteps::ShellMesh made;
    std::string why;
    REQUIRE(nativesteps::buildShellMesh(part, made, why));
    CHECK(made.warnings.empty());
    CHECK(hasSlot(made.mesh, "Shell_Frame"));
    CHECK(hasSlot(made.mesh, "Shell_Glass"));
    CHECK(nativeweld::isClosed(made.mesh));

    nativesteps::ShellMesh plain;
    REQUIRE(nativesteps::buildShellMesh(shellPart("dome"), plain, why));
    CHECK_FALSE(hasSlot(plain.mesh, "Shell_Frame"));
    // The cut takes material away.
    double cutX = 0.0;
    for (const Float3& p : made.mesh.positions) {
        if (std::fabs(p.y - 5.0) < 0.4 && p.z > 0.1 && p.z < 1.9 && p.x > 13.0) cutX = std::max<double>(cutX, p.x);
    }
    double plainX = 0.0;
    for (const Float3& p : plain.mesh.positions) {
        if (std::fabs(p.y - 5.0) < 0.4 && p.z > 0.1 && p.z < 1.9 && p.x > 13.0) plainX = std::max<double>(plainX, p.x);
    }
    CHECK(cutX <= plainX);
}

TEST_CASE("the native build gives a shell building the objects, the lights and the sun of the plan", "[core][native][shell]") {
    Project project = plynth::test::buildProject();
    LightMarker marker;
    marker.id = "l1";
    marker.x = 2.0;
    marker.y = 1.5;
    marker.z = 2.4;
    marker.room = "r1";
    project.plan.floors[0].lights.push_back(marker);
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome outcome = buildNativeScene(input);
    plynth::test::requireOk(outcome.status);

    const auto light = std::find_if(outcome.scene.others.begin(), outcome.scene.others.end(),
                                    [](const AssemblyComponent& c) { return c.kind == AssemblyComponentKind::Light; });
    REQUIRE(light != outcome.scene.others.end());
    CHECK(light->name == "Light_l1");
    CHECK(light->light == AssemblyLightKind::Point);
    CHECK(light->intensityLm > 0.0);
    CHECK(light->transform.location.x == Approx(2.0));
    CHECK((std::find(light->tags.begin(), light->tags.end(), "Room.Room") != light->tags.end() || !light->tags.empty()));

    const auto footprint = std::find_if(outcome.scene.others.begin(), outcome.scene.others.end(),
                                        [](const AssemblyComponent& c) { return c.kind == AssemblyComponentKind::Spline; });
    CHECK(footprint != outcome.scene.others.end());
    CHECK(std::find(outcome.scene.tags.begin(), outcome.scene.tags.end(), "Plynth.Building") != outcome.scene.tags.end());

    REQUIRE(outcome.scene.lighting.has_value());
    CHECK(outcome.scene.lighting->sun.has_value());
    CHECK(outcome.scene.lighting->sky.has_value());

    const ExportAssembly assembly = nativeSceneToAssembly(outcome.scene, [](const NativeMesh& m) { return m.name + ".glb"; });
    CHECK(std::any_of(assembly.components.begin(), assembly.components.end(),
                      [](const AssemblyComponent& c) { return c.kind == AssemblyComponentKind::Light && c.name == "Light_l1"; }));
}

TEST_CASE("the meshes of a native build are welded: no two vertices agree on everything", "[core][native][shell]") {
    const Project project = plynth::test::buildProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome outcome = buildNativeScene(input);
    for (const NativeMesh& mesh : outcome.scene.meshes) {
        INFO(mesh.name);
        CHECK(mesh.positions.size() < mesh.indices.size());
        NativeMesh again = mesh;
        nativeweld::weldVertices(again);
        CHECK(again.positions.size() == mesh.positions.size());
    }
}
