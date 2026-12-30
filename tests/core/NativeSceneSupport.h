#pragma once

#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/Library.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/NativeScene.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::test {

// A project built natively in a folder of its own, with the scene read back from build/building.glb.
struct NativeBuilt {
    explicit NativeBuilt(const std::string& tag) : tmp(tag) {}

    TempDir tmp;
    BuildReport report;
    NativeScene scene;

    // The instances of one kind, in scene order.
    std::vector<const NativeInstance*> ofKind(const std::string& kind) const
    {
        std::vector<const NativeInstance*> found;
        for (const NativeInstance& instance : scene.instances) {
            if (instance.kind == kind) found.push_back(&instance);
        }
        return found;
    }

    // The instance with this object name, or null.
    const NativeInstance* named(const std::string& object) const
    {
        for (const NativeInstance& instance : scene.instances) {
            if (instance.object == object) return &instance;
        }
        return nullptr;
    }

    // The errors of the build, one a line, for a message when a test finds some.
    std::string errors() const
    {
        std::string text;
        for (const BuildProblem& problem : report.problems) {
            if (problem.severity == BuildSeverity::Error) text += problem.code + ": " + problem.message + "\n";
        }
        return text;
    }

    // The problems of the build with this code.
    int problems(const std::string& code) const
    {
        int count = 0;
        for (const BuildProblem& problem : report.problems) count += problem.code == code ? 1 : 0;
        return count;
    }
};

// Builds a project with the native build and reads the building file back. The build must succeed.
inline std::unique_ptr<NativeBuilt> buildNatively(const Project& project, const std::string& tag,
                                                  const std::optional<LibraryPaths>& library = std::nullopt)
{
    auto built = std::make_unique<NativeBuilt>(tag);
    const std::filesystem::path folder = built->tmp.path() / "Project";
    std::filesystem::create_directories(folder);
    BuildRequest request;
    request.projectFolder = folder;
    request.project = project;
    request.library = library;
    built->report = runBuild(request);
    requireOk(built->report.status);
    const GlbRead read = readGlb(folder / "build" / "building.glb");
    requireOk(read.status);
    built->scene = read.scene;
    return built;
}

}
