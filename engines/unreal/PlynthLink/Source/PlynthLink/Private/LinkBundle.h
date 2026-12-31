#pragma once

#include "CoreMinimal.h"

struct FLinkStream
{
	FString Name;
	int64 Offset = 0;
	int64 Length = 0;
	int64 Count = 0;
	FString Type;
};

struct FLinkMesh
{
	FString Id;
	FString Hash;
	FString Asset;
	FString Folder;
	FString File;
	TArray<FLinkStream> Streams;
	TArray<FString> Slots;
	TArray<FIntPoint> Submeshes;
	int64 Vertices = 0;
	int64 Triangles = 0;
	bool bTranslucent = false;
	FString Collision;
	int32 Lods = 0;
	bool bLibrary = false;
	FString LibraryAsset; // the id of the library asset the mesh belongs to, empty for a mesh of the building

	const FLinkStream* FindStream(const TCHAR* Name) const;
};

struct FLinkTexture
{
	FString Hash;
	FString File;
	FString Role;
	bool bSrgb = true;
	int32 Bits = 8;
};

struct FLinkSettings
{
	bool bNanite = true;
	bool bLightmapUvs = false;
	bool bDistanceFields = false;
	bool bBuildInParallel = true;
	int64 BatchMegabytes = 1024;
	FString ContentRoot;
};

struct FLinkBundle
{
	FString Path;
	FString Folder;
	FString Building;
	int32 Axis[3] = { 0, 2, 1 };
	int32 Sign[3] = { 1, 1, 1 };
	double Scale = 100.0;
	FLinkSettings Settings;
	TArray<FLinkMesh> Meshes;
	TArray<FLinkTexture> Textures;

	// Returns the path of a file the bundle names, made absolute against the bundle's own folder.
	FString Resolve(const FString& Relative) const;

	// Returns the determinant of the point mapping, which says whether triangle order must flip.
	int32 MappingDeterminant() const;

	// Maps a point or direction from glTF space to Unreal space; Length is the unit scale (1 for directions).
	FVector3f MapPoint(const FVector3f& Gltf, double Length) const;
};

// Reads a bundle file. Returns false with a sentence in Error when it is unreadable or not a version 1 bundle.
bool ReadLinkBundle(const FString& Path, FLinkBundle& Out, FString& Error);
