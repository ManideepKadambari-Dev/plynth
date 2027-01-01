#pragma once

#include "../Status.h"
#include "LinkBundle.h"
#include "NativeScene.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0. The moving pieces of a native send: each door leaf and window sash is its own mesh of the link bundle with its
// hinge as the pivot (NativeInstance::opening). The Unreal link reads them from <stem>_openings.json, a
// "plynth-openings" file, with "bundle": true to say the meshes are built by the plugin from
// the link bundle and no FBX file is written. Not written, and the answer empty, when the scene has no moving piece.
struct NativeOpeningsOutcome {
    Status status;
    std::string fileName;    // <stem>_openings.json, empty when nothing was written
    int pieces = 0;
};

// What the building's glass mesh holds of the moving pieces (BuildingGlass.h), by the index of the piece's mesh. A piece
// whose glass went there has a still copy without it, which the engine shows away from the player; a piece of glass alone
// has none. rooms are the building's room ids in the order of the room index the panes carry.
struct NativeOpeningsGlass {
    std::map<std::size_t, std::size_t> stillOf;
    std::set<std::size_t> glassOnly;
    std::vector<std::string> rooms;
};

NativeOpeningsOutcome writeNativeOpenings(const NativeScene& scene, const LinkBundle& bundle, const std::filesystem::path& folder,
                                          std::string_view stem, const NativeOpeningsGlass& glass = {});

}
