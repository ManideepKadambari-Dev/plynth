#pragma once

#include "../Status.h"
#include "LinkBundle.h"
#include "NativeScene.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace plynth {

// 0.7.0. The parts file of a native send (issue 169): <stem>_parts.json, the "plynth-export-instances" file that says
// which library assets the building places as parts and props, with the kind of each and where every copy goes. The
// meshes are the library meshes of the link bundle and the library manifest, built by the plugin, so the file names no
// FBX that is written. The Unreal link reads the kind of each library asset from it (prop or part) and checks the
// Blueprint against it. Matrices are row by row, metres, in the building's frame. Not written when the scene places no
// library asset.
struct NativePartsOutcome {
    Status status;
    std::string fileName;     // <stem>_parts.json, empty when nothing was written
    long long placements = 0;
};

NativePartsOutcome writeNativeParts(const NativeScene& scene, const LinkBundle& bundle, const std::filesystem::path& folder,
                                    std::string_view stem);

}
