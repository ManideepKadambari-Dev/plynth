#include "LinkTextures.h"

#include "Async/ParallelFor.h"
#include "AssetImportTask.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Misc/FileHelper.h"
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
	TextureCompressionSettings CompressionOf(const FString& Role, int32 Bits, bool bFromFiles = false)
	{
		if (Role == TEXT("normal") || Role == TEXT("coat_normal"))
		{
			return TC_Normalmap;
		}
		if (Role == TEXT("height"))
		{
			// A library texture is checked against grayscale whatever its depth, as the usual import left it.
			return Bits == 16 && !bFromFiles ? TC_HDR : TC_Grayscale;
		}
		if (Role == TEXT("base_color") || Role == TEXT("emission") || Role == TEXT("specular_tint") || Role == TEXT("sheen_tint")
			|| Role == TEXT("subsurface_radius"))
		{
			return TC_Default;
		}
		return TC_Masks;
	}

	TextureCompressionSettings CompressionFor(const FLinkTexture& Texture)
	{
		return CompressionOf(Texture.Role, Texture.Bits);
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

namespace
{
	// A decoded picture waiting for its texture.
	struct FDecoded
	{
		TArray64<uint8> Raw;
		int32 Width = 0;
		int32 Height = 0;
		int32 Bits = 8;
		ETextureSourceFormat Format = TSF_BGRA8;
		bool bOk = false;
	};

	ERGBFormat FormatFor(ETextureSourceFormat Format, int32 Bits)
	{
		switch (Format)
		{
		case TSF_G8:
		case TSF_G16:
			return ERGBFormat::Gray;
		case TSF_RGBA16:
			return ERGBFormat::RGBA;
		default:
			return ERGBFormat::BGRA;
		}
	}

	bool Decode(IImageWrapperModule& Wrappers, const FString& File, FDecoded& Out)
	{
		TArray64<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *File))
		{
			return false;
		}
		const EImageFormat Kind = Wrappers.DetectImageFormat(Bytes.GetData(), Bytes.Num());
		if (Kind != EImageFormat::PNG && Kind != EImageFormat::JPEG && Kind != EImageFormat::BMP)
		{
			return false;
		}
		TSharedPtr<IImageWrapper> Wrapper = Wrappers.CreateImageWrapper(Kind);
		if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
		{
			return false;
		}
		Out.Width = Wrapper->GetWidth();
		Out.Height = Wrapper->GetHeight();
		const int32 Bits = Wrapper->GetBitDepth();
		const ERGBFormat Source = Wrapper->GetFormat();
		const bool bGray = Source == ERGBFormat::Gray || Source == ERGBFormat::GrayF;
		if (Bits != 8 && Bits != 16)
		{
			return false;
		}
		Out.Bits = Bits;
		Out.Format = bGray ? (Bits == 16 ? TSF_G16 : TSF_G8) : (Bits == 16 ? TSF_RGBA16 : TSF_BGRA8);
		TArray64<uint8> Raw;
		if (!Wrapper->GetRaw(FormatFor(Out.Format, Bits), Bits, Raw) || Raw.Num() == 0)
		{
			return false;
		}
		Out.Raw = MoveTemp(Raw);
		Out.bOk = true;
		return true;
	}
}

void ImportTexturesFast(const FString& Folder, const TArray<FFastTexture>& Textures, TArray<FString>& Failed)
{
	IImageWrapperModule& Wrappers = FModuleManager::LoadModuleChecked<IImageWrapperModule>("ImageWrapper");
	TArray<FDecoded> Decoded;
	Decoded.SetNum(Textures.Num());
	ParallelFor(Textures.Num(), [&](int32 Index) { Decode(Wrappers, Textures[Index].File, Decoded[Index]); });
	for (int32 Index = 0; Index < Textures.Num(); ++Index)
	{
		const FFastTexture& Item = Textures[Index];
		FDecoded& Pixels = Decoded[Index];
		if (!Pixels.bOk)
		{
			Failed.Add(Item.File);
			continue;
		}
		const FString PackagePath = Folder + TEXT("/") + Item.Name;
		UPackage* Package = CreatePackage(*PackagePath);
		UTexture2D* Texture = FindObject<UTexture2D>(Package, *Item.Name);
		const bool bExisted = Texture != nullptr;
		if (!Texture)
		{
			Texture = NewObject<UTexture2D>(Package, FName(*Item.Name), RF_Public | RF_Standalone | RF_Transactional);
		}
		Texture->PreEditChange(nullptr);
		Texture->Source.Init(Pixels.Width, Pixels.Height, 1, 1, Pixels.Format, Pixels.Raw.GetData());
		Pixels.Raw.Empty();
		const bool bNormal = Item.Role == TEXT("normal") || Item.Role == TEXT("coat_normal");
		Texture->CompressionSettings = CompressionOf(Item.Role, Pixels.Bits, true);
		Texture->SRGB = Item.Role == TEXT("base_color") || Item.Role == TEXT("emission") || Item.Role == TEXT("specular_tint")
			|| Item.Role == TEXT("sheen_tint");
		Texture->bFlipGreenChannel = bNormal;
		Texture->MipGenSettings = TMGS_FromTextureGroup;
		Texture->LODGroup = bNormal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
		Texture->DeferCompression = true;
		FMetaData& Meta = Package->GetMetaData();
		Meta.SetValue(Texture, TEXT("PlynthLibrary"), *Item.LibraryTag);
		Meta.SetValue(Texture, SourceTag, *Item.SourceTag);
		Texture->PostEditChange();
		Texture->MarkPackageDirty();
		if (!bExisted)
		{
			FAssetRegistryModule::AssetCreated(Texture);
		}
	}
}
