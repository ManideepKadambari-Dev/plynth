#pragma once

#include "plynth/core/ExportJob.h"
#include "plynth/core/Kit.h"
#include "plynth/core/native/NativeScene.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace plynth {

// The checks an export runs besides the ones on the scene (NativeChecks.h): what the last build says, and the written
// files read back.

// "build_current": fails when the plan changed since the last successful build or there is no build report.
QualityCheckResult buildCurrentCheck(const ExportBuildState& build);

// "build_complete": fails for every error of the last build, each finding naming its plan id. Warnings do not count.
QualityCheckResult buildCompleteCheck(const ExportBuildState& build);

// With no library the furniture is left out and slots show the neutral look. Both are expected for a new user, so a
// check that fails only for those reasons becomes a warning. Any other finding keeps the failure.
void softenNoLibraryChecks(std::vector<QualityCheckResult>& checks);

// "fbx_scale", named "Written files match": every GLB of a plain export is read back from folder and must hold each of
// its objects once, at the size and place it has in the scene. files gives the objects of each file, as indices into the
// scene's instances, by the file's name.
QualityCheckResult writtenFilesCheck(const NativeScene& scene, const std::filesystem::path& folder,
                                     const std::map<std::string, std::vector<std::size_t>>& files);

// The same for an engine link: every mesh file the bundle names is there and whole, and a building mesh has the points
// and size it has in the scene. The bundle lists the meshes in the scene's order. output is the folder the mesh files are
// in.
QualityCheckResult bundleFilesCheck(const NativeScene& scene, const std::filesystem::path& bundleFile,
                                    const std::filesystem::path& output);

// "kit_file": every piece of the modular kit is one mesh of the export at its own origin, with collision. merged names the
// pieces whose copies joined the building's own meshes.
QualityCheckResult kitCheck(const NativeScene& scene, const ModularKit& kit, const std::vector<std::string>& merged);

// "part_collision": warns when the collision of one of the building's own parts reaches past the part or covers little
// of it.
QualityCheckResult partCollisionCheck(const NativeScene& scene);

// A file check that did not run, with the reason.
QualityCheckResult skippedFileCheck(std::string id, std::string name, std::string message);

}
