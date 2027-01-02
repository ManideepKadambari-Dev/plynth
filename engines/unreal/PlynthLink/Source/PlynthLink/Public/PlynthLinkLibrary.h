#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
class UBlueprint;
class UMaterialInstanceConstant;
class UMaterialInterface;
class UStaticMesh;
class UTexture;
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

	// Says which material the slots of meshes show that the next RunBundle makes, so each mesh is built and saved once with
	// its materials. MeshPaths, Slots and Materials go together one to one. A slot that already shows a material keeps it.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static void SetNextMaterials(const TArray<FString>& MeshPaths, const TArray<FString>& Slots, const TArray<UMaterialInterface*>& Materials);

	// Says whether the next RunBundle leaves its meshes loaded and unsaved, for a live change that shows them at once.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static void SetKeepLoaded(bool bKeep);

	// Makes room for work that needs about EstimateBytes: when the editor's available memory minus the estimate would
	// fall under the free floor (6 GB), it finishes every pending compile, collects garbage and looks again. Returns
	// false when the work still would not fit, so the caller stops with a plain message instead of starting it.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool WaitForMemory(int64 EstimateBytes);

	// Starts compressing the imported textures of a batch in the background, so that runs while the batch before is packed and
	// saved. Returns false, starting nothing, when there is no room for it yet; FinishTextureBatch then does it.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool BeginTextureBatch(const TArray<FString>& PackagePaths);

	// Ends a batch of texture imports: finishes the compiles of its textures, saves the packages, unloads them and
	// collects garbage, so the next batch starts from a small editor. Returns one line for the send's notes: the
	// packages, the editor's used memory in megabytes before and after, its peak and the time in ms.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static FString FinishTextureBatch(const TArray<FString>& PackagePaths);

	// Puts materials on slots of a mesh without building the mesh again, which the engine's own call does for every slot: it
	// loads the mesh's full source first, and for the furniture of a house that fills the memory. A slot without a name gets
	// its material's. Slots and Materials go together one to one. Returns false, changing nothing, when they do not fit.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool SetMeshMaterials(UStaticMesh* Mesh, const TArray<int32>& Slots, const TArray<UMaterialInterface*>& Materials);

	// Saves the packages of some assets and frees the ones nothing uses, so a long step does not hold everything it touched.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool SaveAndFree(const TArray<FString>& PackagePaths);

	// Stops Unreal from preparing a Blueprint again after every single part added to it, which for a whole house fills the
	// memory with old copies. Letting it go prepares the Blueprint once when bChanged says that parts came or went.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static void HoldBlueprint(UBlueprint* Blueprint, bool bHold, bool bChanged);

	// Gives the building's own meshes of the next RunBundle these tags before they are saved. Library meshes do not get them.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static void SetNextTags(const TArray<FString>& Names, const TArray<FString>& Values);

	// Adds many parts under one part of a Blueprint at once and returns them in the same order. Unreal's own way looks through
	// the whole Blueprint several times for each part. Returns nothing, and adds nothing, when a name is taken or not allowed.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static TArray<UActorComponent*> AddParts(UBlueprint* Blueprint, const FString& Parent, const TArray<FString>& Names, const TArray<UClass*>& Classes);

	// Takes many parts out of a Blueprint, its placed copies and the Blueprints made from it at once, and returns the names of
	// those it took out. Unreal's own way looks through every loaded part again for each one. A part that holds others, or
	// that the Blueprint's own graph listens to, is left for Unreal's way.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static TArray<FString> RemoveParts(UBlueprint* Blueprint, const TArray<FString>& Names);

	// Brings parts of the placed copies of a Blueprint in line with the Blueprint's own, by name, without compiling it: a new
	// part is made, one that is gone is taken out and any other is drawn again. Compiling makes the whole building again,
	// which takes seconds for a tower. Returns false when a part could not be placed, for the caller to compile.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool UpdatePlacedParts(UBlueprint* Blueprint, const TArray<FString>& Names);

	// Finds the parts that take their values from a Blueprint's own parts: those of its placed copies and of Blueprints made
	// from it. Names and Followers go together one to one, by the name of the Blueprint's part.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static void FindFollowers(UBlueprint* Blueprint, TArray<FString>& Names, TArray<UActorComponent*>& Followers);

	// Hides from Unreal that a part is the pattern of others, or shows it again. A value written to a pattern makes Unreal look
	// through every loaded part for the ones that follow it, which for a tower takes minutes in all. Returns true when the part
	// was one; only then is it to be shown again.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool HidePattern(UObject* Part, bool bHide);

	// Returns the asset at a content path when it is in memory, or nothing. Unreal's own lookups measure the whole collision of
	// a mesh each time they are asked for one, which adds up over a big building.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static UObject* FindLoadedAsset(const FString& Path);

	// True when a Blueprint has changes that were not compiled yet.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool NeedsCompile(UBlueprint* Blueprint);

	// The materials under a content folder that Unreal cannot compile, which it shows as a grey checkerboard, one line each:
	// the asset's name, a tab and the first error. Only materials in memory are looked at, and shaders still being worked on
	// are not waited for.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static TArray<FString> BrokenMaterials(const FString& ContentFolder);

	// Ends a send: finishes the compiles, unloads every saved mesh and texture under a content folder that nothing, such as
	// the open level, uses any more, and collects garbage, so one send after another does not fill the memory. Unsaved ones stay.
	// Returns one line for the send's notes: how many were loaded and how many stay, and the editor's used memory in megabytes before and after.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static FString ReleaseMemory(const FString& ContentFolder);

	// Switches the editor's data validation of saved assets and of changelists on or off, and returns whether it was on.
	// That check loads every saved asset again, which for a whole building and its library fills the memory a send
	// worked to keep free. Plynth turns it off for the length of a send and puts it back after.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool SetDataValidation(bool bEnabled);

	// Imports picture files as textures of a content folder, decoded side by side on every core (PNG, JPEG and BMP of 8 or
	// 16 bits), each with the compression and colour space of its role and the two Plynth tags. Names, Roles, LibraryTags
	// and SourceTags go with Files one to one. FailedFiles lists the files it could not take, for the caller to import
	// another way. Compression waits for FinishTextureBatch. Returns true when every file was taken.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool ImportTexturesFast(const FString& Folder, const TArray<FString>& Files, const TArray<FString>& Names,
								   const TArray<FString>& Roles, const TArray<FString>& LibraryTags, const TArray<FString>& SourceTags,
								   TArray<FString>& FailedFiles);

	// Starts decoding picture files in the background, so ImportTexturesFast finds them ready while the batch before is being
	// saved. EstimateBytes is the memory they need. Returns false, starting nothing, when there is no room for them yet.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool ReadTexturesAhead(const TArray<FString>& Files, int64 EstimateBytes);

	// Sets everything of a material instance in one go: its parent, its static switches, textures, numbers and colours,
	// with one update of the instance at the end. The editor's own setters update the instance after each value, which for
	// a dozen values of each of hundreds of instances is most of the time of a send. The values it held before are cleared.
	UFUNCTION(BlueprintCallable, Category = "Plynth Link")
	static bool FillMaterialInstance(UMaterialInstanceConstant* Instance, UMaterialInterface* Parent, const TMap<FString, bool>& Switches,
									 const TMap<FString, UTexture*>& Textures, const TMap<FString, float>& Scalars,
									 const TMap<FString, FLinearColor>& Vectors);
};
