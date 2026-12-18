#include "PlynthLinkLibrary.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "LinkBundle.h"
#include "LinkMeshes.h"
#include "LinkSteps.h"
#include "LinkTextures.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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

	bool WriteResult(const FString& Path, bool bOk, const FLinkSteps& Steps, const TArray<FLinkMeshResult>& Meshes, uint64 PeakBytes)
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

int32 UPlynthLinkLibrary::GetProtocolVersion()
{
	return 1;
}

bool UPlynthLinkLibrary::RunBundle(const FString& BundlePath, const TArray<FString>& MeshIds, bool bTextures, FString& ResultPath)
{
	ResultPath = ResultPathOf(BundlePath);
	FLinkSteps Steps;
	TArray<FLinkMeshResult> Meshes;
	FLinkBundle Bundle;
	FString Error;
	bool bOk = true;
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
		BuildLinkMeshes(Bundle, TSet<FString>(MeshIds), Meshes, Steps);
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
	bOk &= WriteResult(ResultPath, bOk, Steps, Meshes, Stats.PeakUsedPhysical);
	return bOk;
}
