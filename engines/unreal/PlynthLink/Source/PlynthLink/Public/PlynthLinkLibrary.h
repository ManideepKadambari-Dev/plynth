#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "PlynthLinkLibrary.generated.h"

// The one editor entry point Plynth's Python link calls. The plugin holds no Plynth code: it reads the link bundle
// file and the mesh and texture files it names, and answers with a result file beside the bundle.
UCLASS()
class PLYNTHLINK_API UPlynthLinkLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// The version of the link bundle form this plugin reads. Plynth checks it before it sends a bundle.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static int32 GetProtocolVersion();

	// Builds the meshes of a bundle (all of them when MeshIds is empty) and, when bTextures is set, imports its
	// textures, then writes <Stem>_link_result.json beside the bundle. Returns true when nothing failed.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool RunBundle(const FString& BundlePath, const TArray<FString>& MeshIds, bool bTextures, FString& ResultPath);
};
