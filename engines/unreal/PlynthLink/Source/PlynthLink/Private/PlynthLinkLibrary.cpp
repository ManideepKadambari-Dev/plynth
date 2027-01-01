#include "PlynthLinkLibrary.h"

#include "Async/ParallelFor.h"
#include "DataValidationSettings.h"
#include "MaterialEditingLibrary.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialShared.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "PackageTools.h"
#include "StaticMeshResources.h"
#include "StaticMeshCompiler.h"
#include "TextureCompiler.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/ReferenceChainSearch.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "LinkBundle.h"
#include "LinkMeshes.h"
#include "LinkSave.h"
#include "LinkSteps.h"
#include "LinkTextures.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/PrettyJsonPrintPolicy.h"

namespace
{
	TSharedRef<FJsonValueObject> StepObject(const FString& Step, int32 Ms)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("step"), Step);
		Object->SetNumberField(TEXT("ms"), Ms);
		return MakeShared<FJsonValueObject>(Object);
	}

	FString ResultPathOf(const FString& BundlePath)
	{
		FString Base = FPaths::GetBaseFilename(BundlePath);
		Base.RemoveFromEnd(TEXT("_link"));
		return FPaths::Combine(FPaths::GetPath(BundlePath), Base + TEXT("_link_result.json"));
	}

	bool WriteResult(const FString& Path, bool bOk, const FLinkSteps& Steps, const TArray<FLinkMeshResult>& Meshes, uint64 PeakBytes, const TArray<FLinkBatch>& Batches)
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("format"), TEXT("plynth-link-result"));
		Root->SetNumberField(TEXT("version"), 1);
		Root->SetBoolField(TEXT("ok"), bOk);
		Root->SetStringField(TEXT("engine_version"), FString::Printf(TEXT("%d.%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION, ENGINE_PATCH_VERSION));
		TArray<TSharedPtr<FJsonValue>> StepValues;
		for (const TPair<FString, int32>& Entry : Steps.Entries)
		{
			StepValues.Add(StepObject(Entry.Key, Entry.Value));
		}
		Root->SetArrayField(TEXT("steps"), StepValues);
		TArray<TSharedPtr<FJsonValue>> MeshValues;
		for (const FLinkMeshResult& Mesh : Meshes)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("id"), Mesh.Id);
			Object->SetStringField(TEXT("state"), Mesh.State);
			if (!Mesh.Message.IsEmpty())
			{
				Object->SetStringField(TEXT("message"), Mesh.Message);
			}
			Object->SetNumberField(TEXT("ms"), Mesh.Ms);
			MeshValues.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("meshes"), MeshValues);
		Root->SetNumberField(TEXT("peak_bytes"), static_cast<double>(PeakBytes));
		TArray<TSharedPtr<FJsonValue>> BatchValues;
		for (const FLinkBatch& Batch : Batches)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetNumberField(TEXT("meshes"), Batch.Meshes);
			Object->SetNumberField(TEXT("triangles"), static_cast<double>(Batch.Triangles));
			Object->SetNumberField(TEXT("estimate_bytes"), static_cast<double>(Batch.EstimateBytes));
			Object->SetNumberField(TEXT("used_before"), static_cast<double>(Batch.UsedBefore));
			Object->SetNumberField(TEXT("used_after"), static_cast<double>(Batch.UsedAfter));
			Object->SetNumberField(TEXT("peak_bytes"), static_cast<double>(Batch.PeakBytes));
			Object->SetNumberField(TEXT("ms"), Batch.Ms);
			Object->SetBoolField(TEXT("released"), Batch.bReleased);
			BatchValues.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("batches"), BatchValues);

		FString Text;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		if (!FJsonSerializer::Serialize(Root, Writer))
		{
			return false;
		}
		const FString Temporary = Path + TEXT(".tmp");
		return FFileHelper::SaveStringToFile(Text, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& IFileManager::Get().Move(*Path, *Temporary, true);
	}
}

// The textures compressed at the same time may take this much memory.
constexpr int64 kCompressGroupBytes = 3ll * 1024 * 1024 * 1024;

// The materials for the meshes of the next RunBundle. Only the editor's main thread touches it.
static FLinkSlotMaterials NextMaterials;

void UPlynthLinkLibrary::SetNextMaterials(const TArray<FString>& MeshPaths, const TArray<FString>& Slots, const TArray<UMaterialInterface*>& Materials)
{
	NextMaterials.Empty();
	for (int32 Index = 0; Index < FMath::Min3(MeshPaths.Num(), Slots.Num(), Materials.Num()); ++Index)
	{
		if (Materials[Index])
		{
			NextMaterials.FindOrAdd(MeshPaths[Index]).Add(FName(*Slots[Index]), TStrongObjectPtr<UMaterialInterface>(Materials[Index]));
		}
	}
}

// The tags for the building's own meshes of the next RunBundle.
static TMap<FName, FString> NextTags;

void UPlynthLinkLibrary::SetNextTags(const TArray<FString>& Names, const TArray<FString>& Values)
{
	NextTags.Empty();
	for (int32 Index = 0; Index < FMath::Min(Names.Num(), Values.Num()); ++Index)
	{
		NextTags.Add(FName(*Names[Index]), Values[Index]);
	}
}

// Says whether the next RunBundle leaves its meshes loaded and unsaved.
static bool bKeepLoaded = false;

void UPlynthLinkLibrary::SetKeepLoaded(bool bKeep)
{
	bKeepLoaded = bKeep;
}

int32 UPlynthLinkLibrary::GetProtocolVersion()
{
	return 1;
}

bool UPlynthLinkLibrary::RunBundle(const FString& BundlePath, const TArray<FString>& MeshIds, bool bTextures, FString& ResultPath)
{
	ResultPath = ResultPathOf(BundlePath);
	FLinkSteps Steps;
	TArray<FLinkMeshResult> Meshes;
	TArray<FLinkBatch> Batches;
	FLinkBundle Bundle;
	FString Error;
	bool bOk = true;
	ON_SCOPE_EXIT
	{
		NextMaterials.Empty();
		NextTags.Empty();
		bKeepLoaded = false;
	};
	{
		FLinkStepTimer Timer(Steps, TEXT("read_bundle"));
		bOk = ReadLinkBundle(BundlePath, Bundle, Error);
	}
	if (!bOk)
	{
		UE_LOG(LogTemp, Error, TEXT("Plynth Link: %s"), *Error);
	}
	else
	{
		BuildLinkMeshes(Bundle, TSet<FString>(MeshIds), Meshes, Steps, Batches, NextMaterials, NextTags, bKeepLoaded);
		for (const FLinkMeshResult& Mesh : Meshes)
		{
			bOk &= Mesh.State != TEXT("failed");
		}
		if (bTextures)
		{
			const TArray<FString> Failed = ImportLinkTextures(Bundle, Steps);
			for (const FString& File : Failed)
			{
				UE_LOG(LogTemp, Error, TEXT("Plynth Link: the texture %s could not be imported."), *File);
			}
			bOk &= Failed.IsEmpty();
		}
	}
	const FPlatformMemoryStats Stats = FPlatformMemory::GetStats();
	bOk &= WriteResult(ResultPath, bOk, Steps, Meshes, Stats.PeakUsedPhysical, Batches);
	return bOk;
}

namespace
{
	// Finishes the background compiles of textures and meshes, which hold their source data until they are done.
	void FinishCompiles()
	{
		FTextureCompilingManager::Get().FinishAllCompilation();
		FStaticMeshCompilingManager::Get().FinishAllCompilation();
	}
}

bool UPlynthLinkLibrary::WaitForMemory(int64 EstimateBytes)
{
	const uint64 Need = kLinkFreeFloorBytes + static_cast<uint64>(FMath::Max<int64>(EstimateBytes, 0));
	for (int32 Attempt = 0; Attempt < 3; ++Attempt)
	{
		if (FPlatformMemory::GetStats().AvailablePhysical >= Need)
		{
			return true;
		}
		DropTexturesAhead();
		FinishCompiles();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	// With everything released, a batch goes on below the floor too, as long as the PC can hold it.
	return FPlatformMemory::GetStats().AvailablePhysical >= Need - kLinkFreeFloorBytes + kLinkAloneFloorBytes;
}

bool UPlynthLinkLibrary::SetMeshMaterials(UStaticMesh* Mesh, const TArray<int32>& Slots, const TArray<UMaterialInterface*>& Materials)
{
	if (!Mesh || Slots.Num() != Materials.Num())
	{
		return false;
	}
	TArray<FStaticMaterial>& Entries = Mesh->GetStaticMaterials();
	for (const int32 Slot : Slots)
	{
		if (!Entries.IsValidIndex(Slot))
		{
			return false;
		}
	}
	FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	// The components that show the mesh take the new materials when this goes.
	FStaticMeshComponentRecreateRenderStateContext Shown(Mesh, false);
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		FStaticMaterial& Entry = Entries[Slots[Index]];
		Entry.MaterialInterface = Materials[Index];
		if (!Materials[Index])
		{
			continue;
		}
		if (Entry.MaterialSlotName.IsNone())
		{
			Entry.MaterialSlotName = Materials[Index]->GetFName();
		}
		if (Entry.ImportedMaterialSlotName.IsNone())
		{
			FName Name = Materials[Index]->GetFName();
			const auto bTaken = [&Entries, &Entry](const FName Test)
			{
				return Entries.ContainsByPredicate([&](const FStaticMaterial& Other) { return &Other != &Entry && Other.ImportedMaterialSlotName == Test; });
			};
			for (int32 Number = 1; bTaken(Name); ++Number)
			{
				Name = FName(*FString::Printf(TEXT("%s_%d"), *Materials[Index]->GetName(), Number));
			}
			Entry.ImportedMaterialSlotName = Name;
		}
	}
	Mesh->MarkPackageDirty();
	return true;
}

bool UPlynthLinkLibrary::SaveAndFree(const TArray<FString>& PackagePaths)
{
	FinishCompiles();
	TArray<UPackage*> Packages;
	for (const FString& Path : PackagePaths)
	{
		if (UPackage* Package = FindPackage(nullptr, *Path))
		{
			Packages.Add(Package);
		}
	}
	const bool bSaved = Packages.IsEmpty() || SaveLinkPackages(Packages);
	if (bSaved)
	{
		FreeUnusedAssets(Packages);
	}
	return bSaved;
}

UObject* UPlynthLinkLibrary::FindLoadedAsset(const FString& Path)
{
	if (Path.IsEmpty() || IsGarbageCollecting() || (GEditor && GEditor->PlayWorld))
	{
		return nullptr;
	}
	const FString ObjectPath = Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path);
	UObject* Found = FindObject<UObject>(nullptr, *ObjectPath);
	// A deleted asset is no asset any more, and one that was moved away leaves a pointer to its new place: Unreal answers those.
	return IsValid(Found) && Found->IsAsset() && !Found->IsA<UObjectRedirector>() ? Found : nullptr;
}

void UPlynthLinkLibrary::HoldBlueprint(UBlueprint* Blueprint, bool bHold, bool bChanged)
{
	if (!Blueprint)
	{
		return;
	}
	Blueprint->bSuppressStructurallyModified = bHold;
	if (!bHold && bChanged)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	}
}

TArray<UActorComponent*> UPlynthLinkLibrary::AddParts(UBlueprint* Blueprint, const FString& Parent, const TArray<FString>& Names, const TArray<UClass*>& Classes)
{
	TArray<UActorComponent*> Added;
	USimpleConstructionScript* Parts = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	USCS_Node* Root = Parts ? Parts->FindSCSNode(FName(*Parent)) : nullptr;
	if (!Root || Root->GetSCS() != Parts || Names.Num() != Classes.Num() || !Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass))
	{
		return Added;
	}
	// The names are all checked first, so a refusal leaves the Blueprint as it was.
	FKismetNameValidator Allowed(Blueprint);
	TSet<FName> Taken;
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		bool bTwice = false;
		Taken.Add(FName(*Names[Index]), &bTwice);
		if (bTwice || !Classes[Index] || !Classes[Index]->IsChildOf(USceneComponent::StaticClass()) || Allowed.IsValid(Names[Index]) != EValidatorResult::Ok)
		{
			return Added;
		}
	}
	Blueprint->Modify();
	Parts->SaveToTransactionBuffer();
	Added.Reserve(Names.Num());
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		const FName Name(*Names[Index]);
		FBlueprintEditorUtils::ValidateBlueprintChildVariables(Blueprint, Name);
		USCS_Node* Node = Parts->CreateNode(Classes[Index], Name);
		Node->Modify();
		Root->AddChildNode(Node);
		Added.Add(Node->ComponentTemplate);
	}
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	return Added;
}

TArray<FString> UPlynthLinkLibrary::RemoveParts(UBlueprint* Blueprint, const TArray<FString>& Names)
{
	TArray<FString> Removed;
	USimpleConstructionScript* Parts = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	if (!Parts || !Blueprint->GeneratedClass)
	{
		return Removed;
	}
	TMap<FName, USCS_Node*> Nodes;
	for (USCS_Node* Node : Parts->GetAllNodes())
	{
		if (Node && Node->ComponentTemplate)
		{
			Nodes.Add(Node->GetVariableName(), Node);
		}
	}
	// The parts that follow each one are looked for once, while every part still has its name.
	TArray<FString> Followed;
	TArray<UActorComponent*> Followers;
	FindFollowers(Blueprint, Followed, Followers);
	TMap<FName, TArray<UActorComponent*>> FollowersOf;
	for (int32 Index = 0; Index < Followers.Num(); ++Index)
	{
		FollowersOf.FindOrAdd(FName(*Followed[Index])).Add(Followers[Index]);
	}
	Blueprint->Modify();
	Parts->SaveToTransactionBuffer();
	for (const FString& Text : Names)
	{
		const FName Name(*Text);
		USCS_Node* Node = Nodes.FindRef(Name);
		if (!Node || !Node->GetChildNodes().IsEmpty() || Parts->GetRootNodes().Contains(Node) || Node == Parts->GetDefaultSceneRootNode())
		{
			continue;
		}
		TArray<UK2Node_ComponentBoundEvent*> Events;
		FKismetEditorUtilities::FindAllBoundEventsForComponent(Blueprint, Name, Events);
		if (!Events.IsEmpty())
		{
			continue;
		}
		FBlueprintEditorUtils::RemoveVariableNodes(Blueprint, Name);
		Parts->RemoveNodeAndPromoteChildren(Node);
		Node->SetOnNameChanged(FSCSNodeNameChanged());
		// The old parts make way for a new one of the same name, as in Unreal's own removal.
		const FString Gone = Name.ToString() + TEXT("_REMOVED_") + FGuid::NewGuid().ToString();
		Node->ComponentTemplate->Modify();
		Node->ComponentTemplate->Rename(*Gone, nullptr, REN_DontCreateRedirectors);
		if (const TArray<UActorComponent*>* Found = FollowersOf.Find(Name))
		{
			for (UActorComponent* Follower : *Found)
			{
				if (Cast<UClass>(Follower->GetOuter()))
				{
					Follower->Modify();
				}
				else
				{
					Follower->DestroyComponent();
				}
				Follower->Rename(*Gone, nullptr, REN_DontCreateRedirectors);
			}
		}
		Nodes.Remove(Name);
		Removed.Add(Text);
	}
	if (!Removed.IsEmpty())
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	}
	return Removed;
}

bool UPlynthLinkLibrary::UpdatePlacedParts(UBlueprint* Blueprint, const TArray<FString>& Names)
{
	USimpleConstructionScript* Parts = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	if (!Parts || !Blueprint->GeneratedClass)
	{
		return false;
	}
	TArray<UObject*> Copies;
	GetObjectsOfClass(Blueprint->GeneratedClass, Copies, true, RF_ClassDefaultObject | RF_ArchetypeObject);
	bool bAll = true;
	for (UObject* Copy : Copies)
	{
		AActor* Actor = Cast<AActor>(Copy);
		const UWorld* World = IsValid(Actor) ? Actor->GetWorld() : nullptr;
		if (!World || World->WorldType != EWorldType::Editor)
		{
			continue;
		}
		TMap<FName, UActorComponent*> Have;
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (Component && Component->CreationMethod == EComponentCreationMethod::SimpleConstructionScript)
			{
				Have.Add(Component->GetFName(), Component);
			}
		}
		for (const FString& Text : Names)
		{
			const FName Name(*Text);
			USCS_Node* Node = Parts->FindSCSNode(Name);
			UActorComponent* Old = Have.FindRef(Name);
			// The copies inside an instanced part are written to the Blueprint alone, so it is made again from there.
			if (Node && Node->ComponentTemplate && Old && Old->GetClass() == Node->ComponentTemplate->GetClass()
				&& !Old->IsA<UInstancedStaticMeshComponent>())
			{
				Old->ReregisterComponent();
				continue;
			}
			if (Old)
			{
				Have.Remove(Name);
				Old->DestroyComponent();
			}
			if (!Node)
			{
				continue;
			}
			const USCS_Node* Above = Parts->FindParentNode(Node);
			USceneComponent* Parent = Above ? Cast<USceneComponent>(Have.FindRef(Above->GetVariableName())) : Actor->GetRootComponent();
			UActorComponent* Made = IsValid(Parent) ? Node->ExecuteNodeOnActor(Actor, Parent, nullptr, nullptr, false) : nullptr;
			if (Made)
			{
				Have.Add(Name, Made);
			}
			bAll &= Made != nullptr;
		}
	}
	return bAll;
}

void UPlynthLinkLibrary::FindFollowers(UBlueprint* Blueprint, TArray<FString>& Names, TArray<UActorComponent*>& Followers)
{
	const UClass* Made = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	if (!Made || !Blueprint->SimpleConstructionScript)
	{
		return;
	}
	TMap<FName, FString> Parts;
	for (const USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
	{
		if (Node && Node->ComponentTemplate)
		{
			const FString Name = Node->GetVariableName().ToString();
			Parts.Add(Node->GetVariableName(), Name);
			Parts.Add(Node->ComponentTemplate->GetFName(), Name);
		}
	}
	for (TObjectIterator<UActorComponent> It; It; ++It)
	{
		UActorComponent* Component = *It;
		const UObject* Outer = Component->GetOuter();
		const UClass* Of = Cast<UClass>(Outer);
		const bool bDerived = Of && Of != Made && Of->IsChildOf(Made);
		const bool bPlaced = Outer && !Of && Outer->GetClass()->IsChildOf(Made) && Component->CreationMethod == EComponentCreationMethod::SimpleConstructionScript;
		const FString* Name = (bDerived || bPlaced) && IsValid(Component) ? Parts.Find(Component->GetFName()) : nullptr;
		if (Name)
		{
			Names.Add(*Name);
			Followers.Add(Component);
		}
	}
}

bool UPlynthLinkLibrary::HidePattern(UObject* Part, bool bHide)
{
	if (!Part || (bHide && !Part->HasAnyFlags(RF_ArchetypeObject)))
	{
		return false;
	}
	if (bHide)
	{
		Part->ClearFlags(RF_ArchetypeObject);
	}
	else
	{
		Part->SetFlags(RF_ArchetypeObject);
	}
	return true;
}

bool UPlynthLinkLibrary::NeedsCompile(UBlueprint* Blueprint)
{
	return Blueprint && !Blueprint->IsUpToDate();
}

TArray<FString> UPlynthLinkLibrary::BrokenMaterials(const FString& ContentFolder)
{
	const FString Root = ContentFolder.EndsWith(TEXT("/")) ? ContentFolder : ContentFolder + TEXT("/");
	TArray<FString> Broken;
	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		UMaterialInterface* Material = *It;
		if (!Material->IsAsset() || !Material->GetPathName().StartsWith(Root))
		{
			continue;
		}
		const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
		if (Resource && !Resource->GetCompileErrors().IsEmpty())
		{
			Broken.Add(Material->GetName() + TEXT("\t") + Resource->GetCompileErrors()[0].Replace(TEXT("\n"), TEXT(" ")));
		}
	}
	Broken.Sort();
	return Broken;
}

// True when a Blueprint is shown in an open level or edited in a window, so its building must stay loaded.
static bool BlueprintInUse(UBlueprint* Blueprint)
{
	if (GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Blueprint, false))
	{
		return true;
	}
	TArray<UObject*> Copies;
	if (Blueprint->GeneratedClass)
	{
		GetObjectsOfClass(Blueprint->GeneratedClass, Copies, true, RF_ClassDefaultObject | RF_ArchetypeObject);
	}
	return Copies.ContainsByPredicate([](const UObject* Copy)
	{
		const UWorld* World = Copy->GetWorld();
		return World && World->WorldType != EWorldType::EditorPreview;
	});
}

FString UPlynthLinkLibrary::ReleaseMemory(const FString& ContentFolder)
{
	const uint64 Before = FPlatformMemory::GetStats().UsedPhysical;
	DropTexturesAhead();
	FinishCompiles();
	const FString Root = ContentFolder.EndsWith(TEXT("/")) ? ContentFolder : ContentFolder + TEXT("/");
	TArray<UPackage*> Packages;
	TArray<UPackage*> Holders;
	TArray<UPackage*> Blueprints;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		UPackage* Package = *It;
		if (!Package->GetName().StartsWith(Root) || Package->IsDirty() || Package->HasAnyPackageFlags(PKG_NewlyCreated))
		{
			continue;
		}
		// Meshes and textures hold nearly all of the memory, and a building's Blueprint and the material instances keep
		// them loaded, so those go too when nothing uses them. Levels and the master material are left alone.
		const UObject* Asset = Package->FindAssetInPackage();
		if (Asset && (Asset->IsA<UStaticMesh>() || Asset->IsA<UTexture>()))
		{
			Packages.Add(Package);
		}
		else if (Asset && Asset->IsA<UMaterialInstance>())
		{
			Holders.Add(Package);
		}
		else if (UBlueprint* Blueprint = Cast<UBlueprint>(const_cast<UObject*>(Asset)))
		{
			if (!BlueprintInUse(Blueprint))
			{
				Blueprints.Add(Package);
			}
		}
	}
	const int32 Loaded = Packages.Num();
	TArray<FString> Names;
	for (const UPackage* Package : Packages)
	{
		Names.Add(Package->GetName());
	}
	// The engine's own call for the Blueprints: the thumbnail scene and Python hold on to a class until it tells them. It
	// loads the full source of what it is given, so the meshes and textures go the lighter way below.
	if (!Blueprints.IsEmpty())
	{
		FText Problem;
		UPackageTools::UnloadPackages(Blueprints, Problem);
	}
	Holders.Append(Packages);
	FreeUnusedAssets(Holders);
	int32 Left = 0;
	for (const FString& Name : Names)
	{
		Left += FindPackage(nullptr, *Name) ? 1 : 0;
	}
	FMemory::Trim();
	return FString::Printf(TEXT("Released memory after the send: %d meshes and textures were loaded, %d stay in use, %llu MB before and %llu MB after."),
		Loaded, Left, Before / (1024 * 1024), FPlatformMemory::GetStats().UsedPhysical / (1024 * 1024));
}

// The memory compressing a texture takes: about 12 bytes for each pixel.
static int64 CompressBytes(const UTexture* Texture)
{
	return static_cast<int64>(Texture->Source.GetSizeX()) * Texture->Source.GetSizeY() * 12;
}

bool UPlynthLinkLibrary::BeginTextureBatch(const TArray<FString>& PackagePaths)
{
	TArray<UTexture*> Textures;
	int64 Bytes = 0;
	for (const FString& Path : PackagePaths)
	{
		UPackage* Package = FindPackage(nullptr, *Path);
		if (UTexture* Texture = Package ? Cast<UTexture>(Package->FindAssetInPackage()) : nullptr)
		{
			Textures.Add(Texture);
			Bytes += CompressBytes(Texture);
		}
	}
	if (Bytes > kCompressGroupBytes || FPlatformMemory::GetStats().AvailablePhysical < kLinkFreeFloorBytes + static_cast<uint64>(Bytes))
	{
		return false;
	}
	for (UTexture* Texture : Textures)
	{
		Texture->BeginCachePlatformData();
	}
	return true;
}

FString UPlynthLinkLibrary::FinishTextureBatch(const TArray<FString>& PackagePaths)
{
	const double Start = FPlatformTime::Seconds();
	const uint64 Before = FPlatformMemory::GetStats().UsedPhysical;
	TArray<UPackage*> Packages;
	for (const FString& Path : PackagePaths)
	{
		if (UPackage* Package = FindPackage(nullptr, *Path))
		{
			Packages.Add(Package);
		}
	}
	TArray<TWeakObjectPtr<UTexture>> Watched;
	for (UPackage* Package : Packages)
	{
		TArray<UObject*> Inside;
		GetObjectsWithOuter(Package, Inside, false);
		for (UObject* Object : Inside)
		{
			if (UTexture* Texture = Cast<UTexture>(Object))
			{
				Watched.Add(Texture);
			}
		}
	}
	// Build each texture's compressed data now, one at a time, so it is in the derived data cache when a material needs it.
	// Left for later, the first material to load them starts every compile at once and the editor runs out of memory.
	int32 Compiled = 0;
	{
		// The compressors run side by side on every core: a group of textures is started together and then waited for. One
		// that BeginTextureBatch started goes on from there.
		TArray<UTexture*> Group;
		int64 GroupBytes = 0;
		const auto Run = [&]()
		{
			if (Group.IsEmpty())
			{
				return;
			}
			if (WaitForMemory(GroupBytes))
			{
				for (UTexture* Texture : Group)
				{
					Texture->BeginCachePlatformData();
				}
				for (UTexture* Texture : Group)
				{
					Texture->FinishCachePlatformData();
					++Compiled;
				}
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Plynth Link: not enough free memory to compress %d textures now; left for later."), Group.Num());
			}
			Group.Reset();
			GroupBytes = 0;
		};
		for (const TWeakObjectPtr<UTexture>& Weak : Watched)
		{
			UTexture* Texture = Weak.Get();
			if (!Texture)
			{
				continue;
			}
			const int64 Estimate = CompressBytes(Texture);
			if (!Group.IsEmpty() && GroupBytes + Estimate > kCompressGroupBytes)
			{
				Run();
			}
			Group.Add(Texture);
			GroupBytes += Estimate;
		}
		Run();
	}
	// Saving packs each texture's source pixels one texture after another; packed here first, side by side, a save only writes.
	ParallelFor(Watched.Num(), [&Watched](int32 Index)
	{
		if (UTexture* Texture = Watched[Index].Get())
		{
			Texture->Source.Compress();
		}
	}, EParallelForFlags::Unbalanced);
	const double Packed = FPlatformTime::Seconds();
	if (!Packages.IsEmpty())
	{
		const bool bSaved = SaveLinkPackages(Packages);
		// A saved asset is kept alive by its standalone flag; without it, collecting garbage frees its source data.
		for (const TWeakObjectPtr<UTexture>& Weak : Watched)
		{
			if (UTexture* Texture = Weak.Get())
			{
				Texture->ClearFlags(RF_Standalone);
			}
		}
		FText Problem;
		const bool bUnloaded = UPackageTools::UnloadPackages(Packages, Problem);
		UE_LOG(LogTemp, Display, TEXT("Plynth Link: saved %d, unloaded %d, problem: %s"), bSaved ? 1 : 0, bUnloaded ? 1 : 0, *Problem.ToString());
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	{
		static int32 Explained = 0;
		for (const TWeakObjectPtr<UTexture>& Weak : Watched)
		{
			if (UTexture* Alive = Weak.Get())
			{
				if (Explained++ < 2)
				{
					UE_LOG(LogTemp, Display, TEXT("Plynth Link: %s is still alive after the unload; who holds it:"), *Alive->GetPathName());
					FReferenceChainSearch Search(Alive, EReferenceChainSearchMode::Shortest | EReferenceChainSearchMode::PrintAllResults);
				}
				break;
			}
		}
	}
	{
		static int32 Reports = 0;
		if (Reports++ < 3)
		{
			TMap<FString, int32> Counts;
			int64 SourceBytes = 0;
			int32 Textures = 0;
			for (FThreadSafeObjectIterator It; It; ++It)
			{
				Counts.FindOrAdd(It->GetClass()->GetName())++;
				if (UTexture* Texture = Cast<UTexture>(*It))
				{
					++Textures;
					SourceBytes += Texture->Source.GetSizeOnDisk();
				}
			}
			Counts.ValueSort([](int32 A, int32 B) { return A > B; });
			FString Top;
			int32 Shown = 0;
			for (const TPair<FString, int32>& Pair : Counts)
			{
				Top += FString::Printf(TEXT("%s=%d "), *Pair.Key, Pair.Value);
				if (++Shown >= 14) break;
			}
			UE_LOG(LogTemp, Display, TEXT("Plynth Link: %d textures alive, source %lld MB. Top classes: %s"), Textures, SourceBytes / (1024 * 1024), *Top);
		}
	}
	int32 Still = 0;
	for (const FString& Path : PackagePaths)
	{
		if (FindPackage(nullptr, *Path))
		{
			++Still;
		}
	}
	const FPlatformMemoryStats After = FPlatformMemory::GetStats();
	const uint64 Mb = 1024 * 1024;
	UE_LOG(LogTemp, Display, TEXT("Plynth Link: compressed %d textures in this batch."), Compiled);
	return FString::Printf(TEXT("%d textures (%d still loaded), memory used %llu MB before and %llu MB after, peak %llu MB, %d ms, of it %d ms packing"),
						   Packages.Num(), Still, Before / Mb, After.UsedPhysical / Mb, After.PeakUsedPhysical / Mb,
						   static_cast<int32>((FPlatformTime::Seconds() - Start) * 1000.0), static_cast<int32>((Packed - Start) * 1000.0));
}

bool UPlynthLinkLibrary::SetDataValidation(bool bEnabled)
{
	UDataValidationSettings* Settings = GetMutableDefault<UDataValidationSettings>();
	if (!Settings)
	{
		return false;
	}
	const bool bWasOn = Settings->bValidateOnSave || Settings->bLoadAssetsWhenValidatingChangelists;
	Settings->bValidateOnSave = bEnabled;
	Settings->bLoadAssetsWhenValidatingChangelists = bEnabled;
	return bWasOn;
}

bool UPlynthLinkLibrary::ImportTexturesFast(const FString& Folder, const TArray<FString>& Files, const TArray<FString>& Names,
											const TArray<FString>& Roles, const TArray<FString>& LibraryTags,
											const TArray<FString>& SourceTags, TArray<FString>& FailedFiles)
{
	TArray<FFastTexture> Items;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		FFastTexture Item;
		Item.File = Files[Index];
		Item.Name = Names.IsValidIndex(Index) ? Names[Index] : FString();
		Item.Role = Roles.IsValidIndex(Index) ? Roles[Index] : FString();
		Item.LibraryTag = LibraryTags.IsValidIndex(Index) ? LibraryTags[Index] : FString();
		Item.SourceTag = SourceTags.IsValidIndex(Index) ? SourceTags[Index] : FString();
		Items.Add(MoveTemp(Item));
	}
	FailedFiles.Reset();
	::ImportTexturesFast(Folder, Items, FailedFiles);
	return FailedFiles.IsEmpty();
}

bool UPlynthLinkLibrary::ReadTexturesAhead(const TArray<FString>& Files, int64 EstimateBytes)
{
	return ::ReadTexturesAhead(Files, EstimateBytes, kLinkFreeFloorBytes);
}

bool UPlynthLinkLibrary::FillMaterialInstance(UMaterialInstanceConstant* Instance, UMaterialInterface* Parent, const TMap<FString, bool>& Switches,
											  const TMap<FString, UTexture*>& Textures, const TMap<FString, float>& Scalars,
											  const TMap<FString, FLinearColor>& Vectors)
{
	if (!Instance || !Parent)
	{
		return false;
	}
	Instance->SetParentEditorOnly(Parent, false);
	Instance->ClearParameterValuesEditorOnly();
	for (const TPair<FString, bool>& Pair : Switches)
	{
		Instance->SetStaticSwitchParameterValueEditorOnly(FMaterialParameterInfo(FName(*Pair.Key)), Pair.Value);
	}
	for (const TPair<FString, UTexture*>& Pair : Textures)
	{
		Instance->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(FName(*Pair.Key)), Pair.Value);
	}
	for (const TPair<FString, float>& Pair : Scalars)
	{
		Instance->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(FName(*Pair.Key)), Pair.Value);
	}
	for (const TPair<FString, FLinearColor>& Pair : Vectors)
	{
		Instance->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(FName(*Pair.Key)), Pair.Value);
	}
	UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
	return true;
}
