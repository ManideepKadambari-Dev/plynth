#pragma once

#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportJob.h"
#include "plynth/core/native/NativeScene.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

// What the export report says of a native export, counted from the scene as it was exported.

// Each mesh of a file that holds these objects (indices into the scene's instances), once, in file order.
std::vector<ExportMeshOutput> exportedMeshes(const NativeScene& scene, const std::vector<std::size_t>& instances);

// The simple collision shapes of the building's own meshes: every hull and box, once for each mesh. The kit's pieces and
// the library's assets are not counted, as they are shared with other buildings.
long long collisionShapeCount(const NativeScene& scene);

// The part meshes (all but walls, floors, ceilings, slabs and roofs) an engine link sends without collision, by name,
// sorted: doors and windows, which are walked through, and strips whose box would close a room.
std::vector<std::string> partsWithoutCollision(const NativeScene& scene);

// Every library asset and variant the scene places, sorted: its material choices by slot, and the parts it hides, which
// the build plan knows. plan may be null.
std::vector<ExportPartsAsset> placedAssets(const NativeScene& scene, const BuildPlan* plan);

// How many placed meshes have one of these names.
long long placedMeshCount(const NativeScene& scene, const std::set<std::string>& names);

// The size and write time of each file of a folder, by name.
using FileMarks = std::map<std::string, std::pair<std::uintmax_t, long long>>;
FileMarks fileMarks(const std::filesystem::path& folder);

// Marks the pictures of a report that the folder still holds as they were before, and gives how many there are. A
// picture that waits in newFolder is written new. An empty newFolder has none.
int markReusedTextures(ExportBudgetReport& budget, const FileMarks& before, const std::filesystem::path& folder,
                       const std::filesystem::path& newFolder);

}
