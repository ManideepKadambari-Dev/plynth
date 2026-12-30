#pragma once

#include "plynth/core/Status.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeScene.h"

#include <filesystem>
#include <set>
#include <string>
#include <vector>

// A plain GLB must look right in any glTF viewer, and glTF has fewer places for pictures than the library: roughness and
// metallic share one picture (green and blue) and the opacity is the alpha of the base colour. These make such pictures
// from the library's, with nothing lost, and write the files of a plain export with them.
namespace plynth {

class MaterialCatalog;

namespace nativeexport {
struct State;
}

namespace nativeglb {

// How a glTF material shows an opacity map.
struct OpacityLook {
    bool constant = false;   // one value all over
    float value = 1.0f;      // that value
    bool faded = false;      // most of what shows is partly see-through, so it is blended and not cut out
};

// The materials with the pictures and numbers a standard glTF viewer reads, in the same order. New pictures go into folder,
// each once however many materials share it, and one made before from the same pictures is taken again. packed are the
// hashes of the pictures pack ORM made, whose values count as they are. Notes get a sentence for each picture that could not
// be read. catalog says which library materials are glass and may be null.
std::vector<NativeMaterial> glbMaterials(const std::vector<NativeMaterial>& materials, const std::filesystem::path& folder,
                                         const std::set<std::string>& packed, const MaterialCatalog* catalog,
                                         std::vector<std::string>& notes);

// Writes one GLB file of a plain export into the staging folder: the scene's own meshes with the materials they show and the
// pictures inside. Pictures too big for one file, which holds 4 GB at most, stay beside it in Textures.
Status writePlainGlb(NativeScene& scene, const std::filesystem::path& file, GlbWriteOptions options, nativeexport::State& state);

}

}
