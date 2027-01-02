#include "LinkSave.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "ISourceControlModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UncontrolledChangelistsModule.h"
#include "UnrealEdGlobals.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
	// Unreal stops the whole editor when a background write fails, so the quick way needs plenty of room on the disk.
	constexpr uint64 kFreeDiskBytes = 6ull * 1024 * 1024 * 1024;
	// The most that waits in memory to be written.
	constexpr int64 kWaitingBytes = 256ll * 1024 * 1024;

	// True when there is plenty of room on the disk of a folder.
	bool HasRoom(const FString& Folder)
	{
		uint64 Total = 0;
		uint64 Free = 0;
		return FPlatformMisc::GetDiskTotalAndFreeSpace(Folder, Total, Free) && Free >= kFreeDiskBytes;
	}

	// True when a file can be made in a folder, which is tried once for each folder of a save.
	bool CanWrite(const FString& Folder, TMap<FString, bool>& Tried)
	{
		if (const bool* Known = Tried.Find(Folder))
		{
			return *Known;
		}
		const FString Probe = Folder / (TEXT("plynth-") + FGuid::NewGuid().ToString() + TEXT(".tmp"));
		const bool bWritten = FFileHelper::SaveStringToFile(TEXT("x"), *Probe);
		IFileManager::Get().Delete(*Probe, false, true, true);
		return Tried.Add(Folder, bWritten);
	}

	// Returns the file a package is written to the quick way, or nothing when Unreal's own save has to do it.
	FString NewFileOf(UPackage* Package, TMap<FString, bool>& Tried)
	{
		const FString Name = Package->GetName();
		const UObject* Asset = Package->FindAssetInPackage();
		if (!Asset || !(Asset->IsA<UStaticMesh>() || Asset->IsA<UTexture>()) || Package->HasAnyPackageFlags(PKG_ContainsMap)
			|| !FPackageName::IsValidLongPackageName(Name) || FPackageName::DoesPackageExist(Name) || !GUnrealEd->CanSavePackage(Package))
		{
			return FString();
		}
		const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension());
		FText Problem;
		if (!FFileHelper::IsFilenameValidForSaving(File, Problem) || !CanWrite(FPaths::GetPath(File), Tried))
		{
			return FString();
		}
		return File;
	}
}

bool SaveLinkPackages(const TArray<UPackage*>& Packages)
{
	TArray<UPackage*> Rest;
	TArray<FString> Written;
	TMap<FString, bool> Tried;
	int64 Waiting = 0;
	const bool bQuick = GUnrealEd && GEditor && !GEditor->PlayWorld && !IsRunningCommandlet() && !ISourceControlModule::Get().IsEnabled()
		&& HasRoom(FPaths::ProjectContentDir());
	for (UPackage* Package : Packages)
	{
		if (!Package || !Package->IsDirty())
		{
			continue;
		}
		const FString File = bQuick ? NewFileOf(Package, Tried) : FString();
		if (File.IsEmpty())
		{
			Rest.Add(Package);
			continue;
		}
		// The picture of the asset in the content browser, the way Unreal's own save makes it.
		TArray<FString> Borrowed;
		GUnrealEd->GeneratePackageThumbnailsIfRequired(
			*FString::Printf(TEXT("SavePackage PACKAGE=\"%s\" FILE=\"%s\" SILENT=true"), *Package->GetName(), *File), *GLog, Borrowed);
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Standalone;
		Args.Error = GWarn;
		Args.SaveFlags = SAVE_Async;
		const FSavePackageResultStruct Saved = GEditor->Save(Package, nullptr, *File, Args);
		for (const FString& Name : Borrowed)
		{
			ThumbnailTools::CacheThumbnail(Name, nullptr, Package);
		}
		if (Saved.Result != ESavePackageResult::Success)
		{
			Rest.Add(Package);
			continue;
		}
		Written.Add(File);
		Waiting += FMath::Max<int64>(Saved.TotalFileSize, 0);
		if (Waiting >= kWaitingBytes)
		{
			UPackage::WaitForAsyncFileWrites();
			Waiting = 0;
		}
	}
	// What was saved may be unloaded or read again right after this, so the files have to be there.
	UPackage::WaitForAsyncFileWrites();
	bool bAll = true;
	for (const FString& File : Written)
	{
		bAll &= IFileManager::Get().FileSize(*File) > 0;
	}
	if (!Written.IsEmpty() && FUncontrolledChangelistsModule::Get().IsEnabled())
	{
		for (const FString& File : Written)
		{
			FUncontrolledChangelistsModule::Get().OnSaveWritable(File);
		}
	}
	return (Rest.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(Rest, true)) && bAll;
}
