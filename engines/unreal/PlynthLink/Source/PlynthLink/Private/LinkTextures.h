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

// One texture file for ImportTexturesFast.
struct FFastTexture
{
	FString File;       // absolute
	FString Name;       // the asset name inside the folder
	FString Role;       // the channel: base_color, normal, ...
	FString LibraryTag; // the PlynthLibrary tag value
	FString SourceTag;  // the PlynthSource tag value
};

// Imports each file as a texture asset of the folder: the files are decoded side by side on every core, then each
// texture gets its source data, its compression and colour space for its role and its tags, and is left for the
// texture compiler. Compression is deferred until the caller finishes the batch. A file this cannot read (a format it
// does not handle) is listed in Failed for the caller to import another way. Over an existing asset the source data is
// replaced.
void ImportTexturesFast(const FString& Folder, const TArray<FFastTexture>& Textures, TArray<FString>& Failed);

// Starts decoding files in the background for a later ImportTexturesFast, which then only waits for what is not ready.
// EstimateBytes is the memory the files need. Returns false, starting nothing, when they do not fit beside the files
// already waiting: at most 3 GB, and always FreeFloor left free.
bool ReadTexturesAhead(const TArray<FString>& Files, int64 EstimateBytes, uint64 FreeFloor);

// Lets go of every file read ahead that was not used. Returns true when there was one.
bool DropTexturesAhead();
