#include "LinkBundle.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

const FLinkStream* FLinkMesh::FindStream(const TCHAR* Name) const
{
	for (const FLinkStream& Stream : Streams)
	{
		if (Stream.Name == Name)
		{
			return &Stream;
		}
	}
	return nullptr;
}

FString FLinkBundle::Resolve(const FString& Relative) const
{
	if (!FPaths::IsRelative(Relative))
	{
		return Relative;
	}
	return FPaths::ConvertRelativePathToFull(Folder, Relative);
}

int32 FLinkBundle::MappingDeterminant() const
{
	int32 Result = Sign[0] * Sign[1] * Sign[2];
	const int32 Perm[3] = { Axis[0], Axis[1], Axis[2] };
	int32 Inversions = 0;
	for (int32 A = 0; A < 3; ++A)
	{
		for (int32 B = A + 1; B < 3; ++B)
		{
			Inversions += Perm[A] > Perm[B] ? 1 : 0;
		}
	}
	return (Inversions % 2 == 0) ? Result : -Result;
}

FVector3f FLinkBundle::MapPoint(const FVector3f& Gltf, double Length) const
{
	const float Source[3] = { Gltf.X, Gltf.Y, Gltf.Z };
	return FVector3f(
		static_cast<float>(Length * Sign[0] * Source[Axis[0]]),
		static_cast<float>(Length * Sign[1] * Source[Axis[1]]),
		static_cast<float>(Length * Sign[2] * Source[Axis[2]]));
}

namespace
{
	bool Text(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, FString& Out)
	{
		return Object->TryGetStringField(Name, Out);
	}

	bool Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, int64& Out)
	{
		double Value = 0.0;
		if (!Object->TryGetNumberField(Name, Value))
		{
			return false;
		}
		Out = static_cast<int64>(Value);
		return true;
	}

	bool ReadStream(const TSharedPtr<FJsonObject>& Object, FLinkStream& Stream)
	{
		return Text(Object, TEXT("name"), Stream.Name) && Number(Object, TEXT("offset"), Stream.Offset)
			&& Number(Object, TEXT("length"), Stream.Length) && Number(Object, TEXT("count"), Stream.Count)
			&& Text(Object, TEXT("type"), Stream.Type);
	}

	bool ReadMesh(const TSharedPtr<FJsonObject>& Object, FLinkMesh& Mesh)
	{
		if (!Text(Object, TEXT("id"), Mesh.Id) || !Text(Object, TEXT("hash"), Mesh.Hash) || !Text(Object, TEXT("asset"), Mesh.Asset)
			|| !Text(Object, TEXT("folder"), Mesh.Folder) || !Text(Object, TEXT("file"), Mesh.File)
			|| !Text(Object, TEXT("collision"), Mesh.Collision))
		{
			return false;
		}
		Object->TryGetBoolField(TEXT("translucent"), Mesh.bTranslucent);
		int64 Lods = 0;
		Number(Object, TEXT("lods"), Lods);
		Mesh.Lods = static_cast<int32>(Lods);
		Number(Object, TEXT("vertices"), Mesh.Vertices);
		Number(Object, TEXT("triangles"), Mesh.Triangles);
		Mesh.bLibrary = Object->HasField(TEXT("library"));
		const TSharedPtr<FJsonObject>* Library = nullptr;
		if (Object->TryGetObjectField(TEXT("library"), Library))
		{
			(*Library)->TryGetStringField(TEXT("asset"), Mesh.LibraryAsset);
		}

		const TArray<TSharedPtr<FJsonValue>>* Streams = nullptr;
		if (!Object->TryGetArrayField(TEXT("streams"), Streams))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Streams)
		{
			const TSharedPtr<FJsonObject>* StreamObject = nullptr;
			FLinkStream Stream;
			if (!Value->TryGetObject(StreamObject) || !ReadStream(*StreamObject, Stream))
			{
				return false;
			}
			Mesh.Streams.Add(Stream);
		}
		const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
		if (!Object->TryGetArrayField(TEXT("slots"), Slots))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Slots)
		{
			Mesh.Slots.Add(Value->AsString());
		}
		const TArray<TSharedPtr<FJsonValue>>* Submeshes = nullptr;
		if (!Object->TryGetArrayField(TEXT("submeshes"), Submeshes) || Submeshes->Num() != Mesh.Slots.Num())
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Submeshes)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (!Value->TryGetArray(Pair) || Pair->Num() != 2)
			{
				return false;
			}
			Mesh.Submeshes.Add(FIntPoint(static_cast<int32>((*Pair)[0]->AsNumber()), static_cast<int32>((*Pair)[1]->AsNumber())));
		}
		return true;
	}
}

bool ReadLinkBundle(const FString& Path, FLinkBundle& Out, FString& Error)
{
	FString Content;
	if (!FFileHelper::LoadFileToString(Content, *Path))
	{
		Error = FString::Printf(TEXT("The link bundle %s could not be read."), *Path);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Content), Root) || !Root.IsValid())
	{
		Error = FString::Printf(TEXT("The link bundle %s is not valid JSON."), *Path);
		return false;
	}
	FString Format;
	double Version = 0.0;
	if (!Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("plynth-link-bundle")
		|| !Root->TryGetNumberField(TEXT("version"), Version) || static_cast<int32>(Version) != 1)
	{
		Error = TEXT("The file is not a Plynth link bundle of version 1. Update the Plynth Link plugin or Plynth.");
		return false;
	}
	Out.Path = Path;
	Out.Folder = FPaths::GetPath(FPaths::ConvertRelativePathToFull(Path));
	if (!Text(Root, TEXT("building"), Out.Building))
	{
		Error = TEXT("The link bundle has no building name.");
		return false;
	}

	const TSharedPtr<FJsonObject>* Map = nullptr;
	if (!Root->TryGetObjectField(TEXT("to_unreal"), Map))
	{
		Error = TEXT("The link bundle has no to_unreal mapping.");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Axis = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Sign = nullptr;
	if (!(*Map)->TryGetArrayField(TEXT("axis"), Axis) || !(*Map)->TryGetArrayField(TEXT("sign"), Sign)
		|| Axis->Num() != 3 || Sign->Num() != 3 || !(*Map)->TryGetNumberField(TEXT("scale"), Out.Scale))
	{
		Error = TEXT("The to_unreal mapping of the link bundle is incomplete.");
		return false;
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Out.Axis[Index] = FMath::Clamp(static_cast<int32>((*Axis)[Index]->AsNumber()), 0, 2);
		Out.Sign[Index] = (*Sign)[Index]->AsNumber() < 0.0 ? -1 : 1;
	}

	const TSharedPtr<FJsonObject>* Settings = nullptr;
	if (!Root->TryGetObjectField(TEXT("settings"), Settings))
	{
		Error = TEXT("The link bundle has no settings.");
		return false;
	}
	(*Settings)->TryGetBoolField(TEXT("nanite"), Out.Settings.bNanite);
	(*Settings)->TryGetBoolField(TEXT("lightmap_uvs"), Out.Settings.bLightmapUvs);
	(*Settings)->TryGetBoolField(TEXT("distance_fields"), Out.Settings.bDistanceFields);
	(*Settings)->TryGetBoolField(TEXT("build_in_parallel"), Out.Settings.bBuildInParallel);
	Number(*Settings, TEXT("batch_megabytes"), Out.Settings.BatchMegabytes);
	if (!Text(*Settings, TEXT("content_root"), Out.Settings.ContentRoot) || !Out.Settings.ContentRoot.StartsWith(TEXT("/Game")))
	{
		Error = TEXT("The link bundle has no content root under /Game.");
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
	if (!Root->TryGetArrayField(TEXT("meshes"), Meshes))
	{
		Error = TEXT("The link bundle lists no meshes array.");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Meshes)
	{
		const TSharedPtr<FJsonObject>* MeshObject = nullptr;
		FLinkMesh Mesh;
		if (!Value->TryGetObject(MeshObject) || !ReadMesh(*MeshObject, Mesh))
		{
			Error = TEXT("A mesh entry of the link bundle is incomplete.");
			return false;
		}
		Out.Meshes.Add(MoveTemp(Mesh));
	}

	const TArray<TSharedPtr<FJsonValue>>* Textures = nullptr;
	if (Root->TryGetArrayField(TEXT("textures"), Textures))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Textures)
		{
			const TSharedPtr<FJsonObject>* TextureObject = nullptr;
			FLinkTexture Texture;
			FString Space;
			int64 Bits = 8;
			if (!Value->TryGetObject(TextureObject) || !Text(*TextureObject, TEXT("hash"), Texture.Hash)
				|| !Text(*TextureObject, TEXT("file"), Texture.File) || !Text(*TextureObject, TEXT("role"), Texture.Role)
				|| !Text(*TextureObject, TEXT("colour_space"), Space))
			{
				Error = TEXT("A texture entry of the link bundle is incomplete.");
				return false;
			}
			Number(*TextureObject, TEXT("bits"), Bits);
			Texture.Bits = static_cast<int32>(Bits);
			Texture.bSrgb = Space == TEXT("srgb");
			Out.Textures.Add(MoveTemp(Texture));
		}
	}
	return true;
}
