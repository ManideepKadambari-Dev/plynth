#pragma once

#include "CoreMinimal.h"
#include "LinkBundle.h"
#include "LinkSteps.h"

struct FLinkMeshResult
{
	FString Id;
	FString State;
	FString Message;
	int32 Ms = 0;
};

// What one batch of builds cost: the memory the editor used before and after it, and its peak so far.
struct FLinkBatch
{
	int32 Meshes = 0;
	int64 Triangles = 0;
	uint64 EstimateBytes = 0;
	uint64 UsedBefore = 0;
	uint64 UsedAfter = 0;
	uint64 PeakBytes = 0;
	int32 Ms = 0;
	bool bReleased = false; // finished meshes were saved and unloaded after it, because memory was low
};

// Frees the saved assets of some packages that nothing uses, and leaves the others as they are. Asking the engine to unload
// a package that is in use makes it load the full source of its meshes and textures first, which can fill the memory.
void FreeUnusedAssets(const TArray<UPackage*>& Packages);

// Ends a few frames by hand. Unreal frees the graphics memory of unloaded meshes and textures only when a frame ends, and a
// send holds the editor in one frame from start to finish.
void EndFramesNow();

// Returns the package path a bundle mesh is built at.
FString LinkMeshPackagePath(const FLinkBundle& Bundle, const FLinkMesh& Mesh);

// Memory rules of the builds. The estimate of a mesh's build memory is its triangles times kLinkBytesPerTriangle. It is
// a starting value, not a measurement: a mesh description, the render data and the Nanite cluster build together hold
// roughly a kilobyte for each triangle at their peak, and the first native send peaked at 23.8 GB over 112 building
// meshes, which this value keeps clear of by building few large meshes at once. A build never starts when the editor's
// available memory minus the estimate would fall under kLinkFreeFloorBytes; the batch is finished first, and when memory is still
// short finished meshes are saved and unloaded. A mesh that still does not fit is built on its own down to
// kLinkAloneFloorBytes, so a PC with less memory is slower instead of refused. A mesh whose estimate is half the batch budget or more builds alone.
constexpr uint64 kLinkBytesPerTriangle = 1024;
constexpr uint64 kLinkFreeFloorBytes = 6ull * 1024 * 1024 * 1024;
// What must stay free when a mesh that does not fit above the floor is built on its own.
constexpr uint64 kLinkAloneFloorBytes = 2ull * 1024 * 1024 * 1024;

// Builds the wanted meshes (all of them when Wanted is empty) with every setting made before one build, skipping
// a mesh whose asset already holds its hash. Builds run in batches whose estimated memory fits the bundle's budget and
// the free floor above; each batch's memory is reported in Batches.
void BuildLinkMeshes(const FLinkBundle& Bundle, const TSet<FString>& Wanted, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps,
					 TArray<FLinkBatch>& Batches);
