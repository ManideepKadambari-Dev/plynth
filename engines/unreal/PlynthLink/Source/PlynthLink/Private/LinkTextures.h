#pragma once

#include "CoreMinimal.h"
#include "LinkBundle.h"
#include "LinkSteps.h"

// Returns the package path a bundle texture is imported to: Shared/Textures beside the building's content folder.
FString LinkTexturePackagePath(const FLinkBundle& Bundle, const FLinkTexture& Texture);

// Imports every texture of the bundle once by content hash, with Unreal's own importer and its default (Oodle)
// compression, deferred until save. A texture whose asset already holds its hash is not imported again. Returns the
// files that could not be imported.
TArray<FString> ImportLinkTextures(const FLinkBundle& Bundle, FLinkSteps& Steps);
