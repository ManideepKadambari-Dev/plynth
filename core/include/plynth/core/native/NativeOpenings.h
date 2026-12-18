#pragma once

#include "../Status.h"
#include "LinkBundle.h"
#include "NativeScene.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace plynth {

// 0.7.0. The moving pieces of a native send: each door leaf and window sash is its own mesh of the link bundle with its
// hinge as the pivot (NativeInstance::opening). The Unreal link reads them from <stem>_openings.json, the same
// "plynth-openings" file the Blender export writes, with "bundle": true to say the meshes are built by the plugin from
// the link bundle and no FBX file is written. Not written, and the answer empty, when the scene has no moving piece.
struct NativeOpeningsOutcome {
    Status status;
    std::string fileName;    // <stem>_openings.json, empty when nothing was written
    int pieces = 0;
};

NativeOpeningsOutcome writeNativeOpenings(const NativeScene& scene, const LinkBundle& bundle, const std::filesystem::path& folder,
                                          std::string_view stem);

}
