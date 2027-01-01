#pragma once

#include "CoreMinimal.h"
#include "LinkBundle.h"
#include "LinkSteps.h"
#include "Materials/MaterialInterface.h"
#include "UObject/StrongObjectPtr.h"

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

// Waits for everything Unreal still works out for the meshes of some packages: their build, the distance field and the
// surface cards Lumen lights them with. A mesh freed before that loses the work, and every later load starts it again.
void FinishMeshes(const TArray<UPackage*>& Packages);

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
// The batches whose builds may run at the same time hold together at most this many batch budgets.
constexpr uint64 kLinkBatchesTogether = 4;

// The materials the slots of new meshes show, by the mesh's package path and the slot's name.
using FLinkSlotMaterials = TMap<FString, TMap<FName, TStrongObjectPtr<UMaterialInterface>>>;

// Builds the wanted meshes (all of them when Wanted is empty) with every setting made before one build, skipping
// a mesh whose asset already holds its hash. Builds run in batches whose estimated memory fits the bundle's budget and
// the free floor above; each batch's memory is reported in Batches. A slot that shows nothing yet gets its material from
// Materials before the build, so the mesh is saved once and not again for its materials. Meshes that are not of the library get Tags for the same reason.
void BuildLinkMeshes(const FLinkBundle& Bundle, const TSet<FString>& Wanted, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps,
					 TArray<FLinkBatch>& Batches, const FLinkSlotMaterials& Materials,
					 const TMap<FName, FString>& Tags, bool bKeepLoaded = false);
