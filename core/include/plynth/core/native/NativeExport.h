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

// 0.7.0 (issue 333). The native form of runExport (Export.h), which calls it when request.engine is Native. It
// reads build/building.glb (GlbReader.h) where the Blender export reads building.blend, and runs the Export phase
// steps of NativeBuild.h on the scene: export LODs when asked, the far version, textures copied as they are (no
// PNG re-save, no resize), then writes GLB only, never FBX:
//   plain export    export/<file of each group>.glb with embedded textures (one file for Single), the materials
//                   file, the assembly, the report
//   engine link     the link's output folder: the assembly, the materials file, the link bundle with its per mesh
//                   files (LinkBundle.h), the report
// The same lock, staging folder, quality checks (QualityCheck.h, run in core), reuse by hash and report as a
// Blender export. steps holds "prepare" from core first, then each export step, then "write_glb" and, for a link,
// "link_bundle". The report has engine Native, format "glb", and linkBundleFile for a link. Needs no Blender.
// One scene material as an export materials entry. Texture files come from textureFile by content hash (the path
// inside the export folder); a hash it lacks keeps the library file's own path.
ExportMaterial nativeExportMaterial(const NativeMaterial& material, const std::map<std::string, std::string>& textureFile);

ExportReport runNativeExport(const ExportRequest& request,
                             const std::function<void(const ExportProgress&)>& onProgress = {},
                             std::stop_token stop = {});

}
