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

// Returns the package path a bundle mesh is built at.
FString LinkMeshPackagePath(const FLinkBundle& Bundle, const FLinkMesh& Mesh);

// Builds the wanted meshes (all of them when Wanted is empty) with every setting made before one build, skipping
// a mesh whose asset already holds its hash. Memory is capped per batch and garbage is collected between batches.
void BuildLinkMeshes(const FLinkBundle& Bundle, const TSet<FString>& Wanted, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps);
