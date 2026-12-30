#pragma once

#include "../Export.h"
#include "../ExportMaterials.h"
#include "NativeBuild.h"
#include "NativeScene.h"

#include <functional>
#include <map>
#include <stop_token>
#include <string>

namespace plynth {

class MaterialCatalog;

// 0.7.0 (issue 333). The export behind runExport (Export.h). It reads build/building.glb (GlbReader.h) and runs the Export phase
// steps of NativeBuild.h on the scene: export LODs when asked, the far version, textures copied as they are (no
// PNG re-save, no resize), then writes GLB only, never FBX:
//   plain export    export/<file of each group>.glb with embedded textures (one file for Single), the materials
//                   file, the assembly, the report. Its materials are joined for glTF first (steps/GlbPictures.h):
//                   roughness and metallic in one picture, the opacity in the alpha of the base colour
//   engine link     the link's output folder: the assembly, the materials file, the link bundle with its per mesh
//                   files (LinkBundle.h), the report
// The lock, staging folder, quality checks (QualityCheck.h, run in core), reuse by hash and report. steps holds
// "prepare" from core first, then each export step, then "write_glb" and, for a link, "link_bundle". The report has
// format "glb", and linkBundleFile for a link. Needs no Blender.
// The key of a texture in the textureFile of nativeExportMaterial that also names the kind of picture its role makes
// it: "<hash>:colour" (base_color, emission, specular_tint, sheen_tint), "<hash>:normal" (normal, coat_normal),
// "<hash>:height", "<hash>:radius" (subsurface_radius) or "<hash>:mask" (every other role). An engine gives each kind
// its own compression and colour space, so two pictures of equal bytes and different kinds, such as a white base
// colour and a white transmission map, must stay two files.
std::string nativeTextureKey(const LibraryTexture& texture);

// What a scene material is made of (catalog/MaterialClass.h), by the rules exportMaterialSet has for a built material: a library
// material has the class of its catalog record, or without one the class its id's words give; a build slot without a
// library material has the class of its neutral surface; a material of a library asset the class the words of its own
// name give. A transmission map makes it glass, and an asset's material is never glass by its name alone. A material an
// export step made is light when it glows, else other. catalog may be null.
MaterialClass nativeMaterialClass(const NativeMaterial& material, const MaterialCatalog* catalog);

// One scene material as an export materials entry. Texture files come from textureFile (the path inside the export
// folder) by nativeTextureKey first, then by content hash alone; a texture it lacks keeps the library file's own path.
// catalog gives library materials their class; without it their ids do.
ExportMaterial nativeExportMaterial(const NativeMaterial& material, const std::map<std::string, std::string>& textureFile,
                                    const MaterialCatalog* catalog = nullptr);

}
