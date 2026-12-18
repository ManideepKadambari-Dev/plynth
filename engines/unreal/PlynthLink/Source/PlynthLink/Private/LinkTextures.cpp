#include "LinkTextures.h"

#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/Texture.h"
#include "Factories/TextureFactory.h"
#include "IAssetTools.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	const TCHAR* const SourceTag = TEXT("PlynthSource");
	const int32 BatchFiles = 32;

	// The compression a texture of a role gets, the same table the Python link applies afterwards.
	TextureCompressionSettings CompressionFor(const FLinkTexture& Texture)
	{
		const FString& Role = Texture.Role;
		if (Role == TEXT("normal") || Role == TEXT("coat_normal"))
		{
			return TC_Normalmap;
		}
		if (Role == TEXT("height"))
		{
			return Texture.Bits == 16 ? TC_HDR : TC_Grayscale;
		}
		if (Role == TEXT("base_color") || Role == TEXT("emission") || Role == TEXT("specular_tint") || Role == TEXT("sheen_tint")
			|| Role == TEXT("subsurface_radius"))
		{
			return TC_Default;
		}
		return TC_Masks;
	}

	bool HasHash(UTexture* Texture, const FString& Hash)
	{
		return Texture->GetOutermost()->GetMetaData().GetValue(Texture, SourceTag) == Hash;
	}
}

FString LinkTexturePackagePath(const FLinkBundle& Bundle, const FLinkTexture& Texture)
{
	return FPaths::GetPath(Bundle.Settings.ContentRoot) + TEXT("/Shared/Textures");
}

TArray<FString> ImportLinkTextures(const FLinkBundle& Bundle, FLinkSteps& Steps)
{
	FLinkStepTimer Timer(Steps, TEXT("textures"));
	TArray<FString> Failed;
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();

	TArray<const FLinkTexture*> Todo;
	for (const FLinkTexture& Texture : Bundle.Textures)
	{
		const FString Name = TEXT("T_") + Texture.Hash;
		const FString Path = LinkTexturePackagePath(Bundle, Texture) + TEXT("/") + Name + TEXT(".") + Name;
		UTexture* Existing = LoadObject<UTexture>(nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (!Existing || !HasHash(Existing, Texture.Hash))
		{
			Todo.Add(&Texture);
		}
	}

	for (int32 First = 0; First < Todo.Num(); First += BatchFiles)
	{
		TArray<TStrongObjectPtr<UAssetImportTask>> Held;
		TArray<UAssetImportTask*> Tasks;
		for (int32 Index = First; Index < FMath::Min(First + BatchFiles, Todo.Num()); ++Index)
		{
			const FLinkTexture& Texture = *Todo[Index];
			UTextureFactory* Factory = NewObject<UTextureFactory>();
			Factory->CompressionSettings = CompressionFor(Texture);
			Factory->bFlipNormalMapGreenChannel = Texture.Role == TEXT("normal") || Texture.Role == TEXT("coat_normal");
			Factory->bDeferCompression = true;
			Factory->bUseHashAsGuid = true;
			Factory->bCreateMaterial = false;

			UAssetImportTask* Task = NewObject<UAssetImportTask>();
			Task->Filename = Bundle.Resolve(Texture.File);
			Task->DestinationPath = LinkTexturePackagePath(Bundle, Texture);
			Task->DestinationName = TEXT("T_") + Texture.Hash;
			Task->bReplaceExisting = true;
			Task->bReplaceExistingSettings = true;
			Task->bAutomated = true;
			Task->bSave = false;
			Task->Factory = Factory;
			Held.Emplace(Task);
			Tasks.Add(Task);
		}
		Tools.ImportAssetTasks(Tasks);
		for (int32 Index = 0; Index < Tasks.Num(); ++Index)
		{
			const FLinkTexture& Texture = *Todo[First + Index];
			bool bMade = false;
			for (UObject* Object : Tasks[Index]->GetObjects())
			{
				if (UTexture* Made = Cast<UTexture>(Object))
				{
					Made->GetOutermost()->GetMetaData().SetValue(Made, SourceTag, *Texture.Hash);
					Made->MarkPackageDirty();
					bMade = true;
				}
			}
			if (!bMade)
			{
				Failed.Add(Texture.File);
			}
		}
		Held.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	return Failed;
}
