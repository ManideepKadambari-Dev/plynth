#include "LinkMeshes.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	const TCHAR* const SourceTag = TEXT("PlynthSource");
	const TCHAR* const SettingsTag = TEXT("PlynthLinkSettings");

	// A mesh read and converted, waiting for its build.
	struct FPending
	{
		const FLinkMesh* Source = nullptr;
		TStrongObjectPtr<UStaticMesh> Mesh;
		FMeshDescription Description;
		TArray<TArray<FVector>> Hulls;
		double Start = 0.0;
		FString SettingsKey;
		bool bExisted = false;
	};

	int32 BytesPerType(const FString& Type)
	{
		if (Type == TEXT("f32x2")) return 8;
		if (Type == TEXT("f32x3")) return 12;
		if (Type == TEXT("f32x4")) return 16;
		if (Type == TEXT("u32")) return 4;
		return 0;
	}

	// Copies one stream of the mesh file into an array. Returns false when the stream does not fit the file.
	template <typename T>
	bool ReadStream(const FLinkStream& Stream, const TArray64<uint8>& File, TArray<T>& Out)
	{
		const int32 Stride = BytesPerType(Stream.Type);
		if (Stride != sizeof(T) || Stream.Length != Stream.Count * Stride || Stream.Offset < 0
			|| Stream.Offset + Stream.Length > File.Num())
		{
			return false;
		}
		Out.SetNumUninitialized(static_cast<int32>(Stream.Count));
		if (Stream.Length > 0)
		{
			FMemory::Memcpy(Out.GetData(), File.GetData() + Stream.Offset, Stream.Length);
		}
		return true;
	}

	FString SettingsKeyOf(const FLinkBundle& Bundle, const FLinkMesh& Mesh)
	{
		return FString::Printf(TEXT("v1;nanite=%d;lightmap=%d;df=%d;translucent=%d;collision=%s;map=%d%d%d,%d%d%d,%g"),
			Bundle.Settings.bNanite ? 1 : 0, Bundle.Settings.bLightmapUvs ? 1 : 0, Bundle.Settings.bDistanceFields ? 1 : 0,
			Mesh.bTranslucent ? 1 : 0, *Mesh.Collision, Bundle.Axis[0], Bundle.Axis[1], Bundle.Axis[2],
			Bundle.Sign[0], Bundle.Sign[1], Bundle.Sign[2], Bundle.Scale);
	}

	bool HasTag(UStaticMesh* Mesh, const TCHAR* Key, const FString& Value)
	{
		return Mesh->GetOutermost()->GetMetaData().GetValue(Mesh, Key) == Value;
	}

	// Converts the mesh's streams into a mesh description in Unreal's space. Returns false with a sentence in Error.
	bool MakeDescription(const FLinkBundle& Bundle, const FLinkMesh& Mesh, const TArray64<uint8>& File, FPending& Pending,
		bool& bHasUv1, bool& bHasTangents, bool& bBigUv, FString& Error)
	{
		const FLinkStream* PositionStream = Mesh.FindStream(TEXT("position"));
		const FLinkStream* NormalStream = Mesh.FindStream(TEXT("normal"));
		const FLinkStream* IndexStream = Mesh.FindStream(TEXT("index"));
		if (!PositionStream || !NormalStream || !IndexStream)
		{
			Error = TEXT("The mesh lacks a position, normal or index stream.");
			return false;
		}
		TArray<FVector3f> Positions, Normals;
		TArray<uint32> Indices;
		if (!ReadStream(*PositionStream, File, Positions) || !ReadStream(*NormalStream, File, Normals)
			|| !ReadStream(*IndexStream, File, Indices) || Normals.Num() != Positions.Num())
		{
			Error = TEXT("A stream does not fit the mesh file.");
			return false;
		}
		const int32 VertexCount = Positions.Num();

		TArray<FVector4f> Tangents;
		TArray<FVector2f> Uv0, Uv1;
		bHasTangents = false;
		bHasUv1 = false;
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("tangent")))
		{
			bHasTangents = ReadStream(*Stream, File, Tangents) && Tangents.Num() == VertexCount;
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("uv0")))
		{
			if (!ReadStream(*Stream, File, Uv0) || Uv0.Num() != VertexCount)
			{
				Error = TEXT("The uv0 stream does not fit the mesh file.");
				return false;
			}
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("uv1")))
		{
			bHasUv1 = ReadStream(*Stream, File, Uv1) && Uv1.Num() == VertexCount;
		}
		for (const FLinkStream& Stream : Mesh.Streams)
		{
			if (Stream.Name.StartsWith(TEXT("hull_")))
			{
				TArray<FVector3f> Raw;
				if (ReadStream(Stream, File, Raw) && Raw.Num() >= 4)
				{
					TArray<FVector>& Hull = Pending.Hulls.AddDefaulted_GetRef();
					for (const FVector3f& Point : Raw)
					{
						Hull.Add(FVector(Bundle.MapPoint(Point, Bundle.Scale)));
					}
				}
			}
		}

		FMeshDescription& Description = Pending.Description;
		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();
		Description.ReserveNewVertices(VertexCount);
		Description.ReserveNewVertexInstances(VertexCount);
		Description.ReserveNewTriangles(Indices.Num() / 3);
		Description.ReserveNewPolygonGroups(Mesh.Slots.Num());

		TVertexAttributesRef<FVector3f> PositionAttribute = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> NormalAttribute = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> TangentAttribute = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> SignAttribute = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector2f> UvAttribute = Attributes.GetVertexInstanceUVs();
		UvAttribute.SetNumChannels(bHasUv1 ? 2 : 1);

		const float Handedness = static_cast<float>(Bundle.MappingDeterminant());
		TMap<FVector3f, FVertexID> Welded;
		Welded.Reserve(VertexCount);
		TArray<FVertexID> VertexIds;
		TArray<FVertexInstanceID> InstanceIds;
		VertexIds.SetNumUninitialized(VertexCount);
		InstanceIds.SetNumUninitialized(VertexCount);
		bBigUv = false;
		for (int32 Index = 0; Index < VertexCount; ++Index)
		{
			const FVector3f Point = Bundle.MapPoint(Positions[Index], Bundle.Scale);
			FVertexID* Found = Welded.Find(Point);
			FVertexID VertexId;
			if (Found)
			{
				VertexId = *Found;
			}
			else
			{
				VertexId = Description.CreateVertex();
				PositionAttribute.Set(VertexId, Point);
				Welded.Add(Point, VertexId);
			}
			const FVertexInstanceID InstanceId = Description.CreateVertexInstance(VertexId);
			VertexIds[Index] = VertexId;
			InstanceIds[Index] = InstanceId;
			NormalAttribute.Set(InstanceId, Bundle.MapPoint(Normals[Index], 1.0).GetSafeNormal());
			if (bHasTangents)
			{
				const FVector4f& Tangent = Tangents[Index];
				TangentAttribute.Set(InstanceId, Bundle.MapPoint(FVector3f(Tangent.X, Tangent.Y, Tangent.Z), 1.0).GetSafeNormal());
				SignAttribute.Set(InstanceId, Tangent.W * Handedness);
			}
			if (Uv0.Num() > 0)
			{
				UvAttribute.Set(InstanceId, 0, Uv0[Index]);
				bBigUv |= FMath::Abs(Uv0[Index].X) > 16.f || FMath::Abs(Uv0[Index].Y) > 16.f;
			}
			if (bHasUv1)
			{
				UvAttribute.Set(InstanceId, 1, Uv1[Index]);
			}
		}

		const bool bFlip = Bundle.MappingDeterminant() > 0;
		for (int32 Slot = 0; Slot < Mesh.Slots.Num(); ++Slot)
		{
			const FPolygonGroupID Group = Description.CreatePolygonGroup();
			Attributes.GetPolygonGroupMaterialSlotNames().Set(Group, FName(*Mesh.Slots[Slot]));
			const int64 First = Mesh.Submeshes[Slot].X;
			const int64 Count = Mesh.Submeshes[Slot].Y;
			if (First < 0 || Count < 0 || Count % 3 != 0 || First + Count > Indices.Num())
			{
				Error = FString::Printf(TEXT("The submesh of slot %s does not fit the index stream."), *Mesh.Slots[Slot]);
				return false;
			}
			for (int64 At = First; At < First + Count; At += 3)
			{
				const uint32 A = Indices[At], B = Indices[At + (bFlip ? 2 : 1)], C = Indices[At + (bFlip ? 1 : 2)];
				if (A >= static_cast<uint32>(VertexCount) || B >= static_cast<uint32>(VertexCount) || C >= static_cast<uint32>(VertexCount))
				{
					Error = TEXT("An index points past the vertices.");
					return false;
				}
				if (VertexIds[A] == VertexIds[B] || VertexIds[B] == VertexIds[C] || VertexIds[A] == VertexIds[C])
				{
					continue;
				}
				const FVertexInstanceID Corners[3] = { InstanceIds[A], InstanceIds[B], InstanceIds[C] };
				Description.CreateTriangle(Group, TArrayView<const FVertexInstanceID>(Corners, 3));
			}
		}
		return Description.Triangles().Num() > 0;
	}

	void SetMeshSettings(UStaticMesh* Mesh, const FLinkBundle& Bundle, const FLinkMesh& Source, bool bHasUv1, bool bHasTangents, bool bBigUv)
	{
		Mesh->SetNumSourceModels(1);
		FMeshBuildSettings& Build = Mesh->GetSourceModel(0).BuildSettings;
		Build.bRecomputeNormals = false;
		Build.bRecomputeTangents = !bHasTangents;
		Build.bUseMikkTSpace = true;
		Build.bGenerateLightmapUVs = false;
		Build.bUseFullPrecisionUVs = bBigUv;
		Build.DistanceFieldResolutionScale = Bundle.Settings.bDistanceFields ? 1.0f : 0.0f;
		const bool bLightmap = bHasUv1 && Bundle.Settings.bLightmapUvs;
		Build.SrcLightmapIndex = bLightmap ? 1 : 0;
		Build.DstLightmapIndex = bLightmap ? 1 : 0;
		Mesh->SetLightMapCoordinateIndex(bLightmap ? 1 : 0);

		FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
		Nanite.bEnabled = Bundle.Settings.bNanite && !Source.bTranslucent;
		Nanite.KeepPercentTriangles = 1.0f;
		Nanite.TrimRelativeError = 0.0f;
		Mesh->SetNaniteSettings(Nanite);

		TArray<FStaticMaterial> Old = Mesh->GetStaticMaterials();
		TArray<FStaticMaterial> Slots;
		for (const FString& Slot : Source.Slots)
		{
			UMaterialInterface* Kept = nullptr;
			for (const FStaticMaterial& Material : Old)
			{
				if (Material.MaterialSlotName == FName(*Slot))
				{
					Kept = Material.MaterialInterface;
				}
			}
			Slots.Emplace(Kept, FName(*Slot), FName(*Slot));
		}
		Mesh->SetStaticMaterials(Slots);
	}

	// Sets the section table the way BuildFromMeshDescriptions does, after a build made another way.
	void SetSectionInfos(UStaticMesh* Mesh)
	{
		if (!Mesh->GetRenderData())
		{
			return;
		}
		for (int32 Lod = 0; Lod < Mesh->GetRenderData()->LODResources.Num(); ++Lod)
		{
			const FStaticMeshLODResources& Resources = Mesh->GetRenderData()->LODResources[Lod];
			for (int32 Section = 0; Section < Resources.Sections.Num(); ++Section)
			{
				FMeshSectionInfo Info;
				Info.MaterialIndex = Resources.Sections[Section].MaterialIndex;
				Info.bEnableCollision = Resources.Sections[Section].bEnableCollision;
				Info.bCastShadow = Resources.Sections[Section].bCastShadow;
				Mesh->GetSectionInfoMap().Set(Lod, Section, Info);
			}
		}
	}

	// Adds the simple collision the bundle asks for, after the build.
	void AddCollision(UStaticMesh* Mesh, const FLinkMesh& Source, const FPending& Pending)
	{
		if (Source.Collision == TEXT("none"))
		{
			return;
		}
		if (!Mesh->GetBodySetup())
		{
			Mesh->CreateBodySetup();
		}
		UBodySetup* Body = Mesh->GetBodySetup();
		if (!Body)
		{
			return;
		}
		Body->InvalidatePhysicsData();
		Body->AggGeom.EmptyElements();
		if (Source.Collision == TEXT("ucx") && Pending.Hulls.Num() > 0)
		{
			for (const TArray<FVector>& Hull : Pending.Hulls)
			{
				FKConvexElem Convex;
				Convex.VertexData = Hull;
				Convex.UpdateElemBox();
				Body->AggGeom.ConvexElems.Add(Convex);
			}
		}
		else if (Source.Collision == TEXT("convex") && Pending.Hulls.Num() > 0)
		{
			FKConvexElem Convex;
			Convex.VertexData = Pending.Hulls[0];
			Convex.UpdateElemBox();
			Body->AggGeom.ConvexElems.Add(Convex);
		}
		else
		{
			const FBoxSphereBounds Bounds = Mesh->GetBounds();
			FKBoxElem Box;
			Box.Center = Bounds.Origin;
			Box.X = static_cast<float>(Bounds.BoxExtent.X * 2.0);
			Box.Y = static_cast<float>(Bounds.BoxExtent.Y * 2.0);
			Box.Z = static_cast<float>(Bounds.BoxExtent.Z * 2.0);
			Body->AggGeom.BoxElems.Add(Box);
		}
		Body->CreatePhysicsMeshes();
	}

	// Builds a batch with one build for each mesh, one after another or together through the async compiler.
	void BuildBatch(const FLinkBundle& Bundle, TArray<TUniquePtr<FPending>>& Batch, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps)
	{
		if (Batch.IsEmpty())
		{
			return;
		}
		const bool bTogether = Bundle.Settings.bBuildInParallel && Batch.Num() > 1;
		const double Start = FPlatformTime::Seconds();
		TArray<UStaticMesh*> Meshes;
		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_build"));
			if (bTogether)
			{
				UStaticMesh::FCommitMeshDescriptionParams Commit;
				Commit.bMarkPackageDirty = true;
				Commit.bUseHashAsGuid = true;
				for (TUniquePtr<FPending>& Pending : Batch)
				{
					UStaticMesh* Mesh = Pending->Mesh.Get();
					Mesh->CreateMeshDescription(0, MoveTemp(Pending->Description));
					Mesh->CommitMeshDescription(0, Commit);
					Meshes.Add(Mesh);
				}
				UStaticMesh::FBuildParameters Parameters;
				Parameters.bInSilent = true;
				UStaticMesh::BatchBuild(Meshes, Parameters);
				FStaticMeshCompilingManager::Get().FinishCompilation(Meshes);
				for (UStaticMesh* Mesh : Meshes)
				{
					SetSectionInfos(Mesh);
				}
			}
			else
			{
				UStaticMesh::FBuildMeshDescriptionsParams Params;
				Params.bUseHashAsGuid = true;
				Params.bFastBuild = false;
				Params.bBuildSimpleCollision = false;
				for (TUniquePtr<FPending>& Pending : Batch)
				{
					TArray<const FMeshDescription*> Descriptions;
					Descriptions.Add(&Pending->Description);
					Pending->Mesh->BuildFromMeshDescriptions(Descriptions, Params);
					Meshes.Add(Pending->Mesh.Get());
				}
			}
		}
		const int32 TotalMs = static_cast<int32>((FPlatformTime::Seconds() - Start) * 1000.0);

		FLinkStepTimer Finish(Steps, TEXT("mesh_finish"));
		for (int32 Index = 0; Index < Batch.Num(); ++Index)
		{
			FPending& Pending = *Batch[Index];
			UStaticMesh* Mesh = Pending.Mesh.Get();
			FLinkMeshResult Result;
			Result.Id = Pending.Source->Id;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!Render || Render->LODResources.Num() == 0 || Render->LODResources[0].GetNumTriangles() == 0)
			{
				Result.State = TEXT("failed");
				Result.Message = TEXT("Unreal Engine built no triangles from the mesh.");
			}
			else
			{
				AddCollision(Mesh, *Pending.Source, Pending);
				UMetaData& Meta = Mesh->GetOutermost()->GetMetaData();
				Meta.SetValue(Mesh, SourceTag, *Pending.Source->Hash);
				Meta.SetValue(Mesh, SettingsTag, *Pending.SettingsKey);
				Mesh->MarkPackageDirty();
				if (!Pending.bExisted)
				{
					FAssetRegistryModule::AssetCreated(Mesh);
				}
				Mesh->ClearMeshDescription(0);
				Result.State = TEXT("built");
			}
			Result.Ms = bTogether ? TotalMs / Batch.Num() : static_cast<int32>((FPlatformTime::Seconds() - Pending.Start) * 1000.0);
			Results.Add(Result);
		}
		Batch.Reset();
	}
}

FString LinkMeshPackagePath(const FLinkBundle& Bundle, const FLinkMesh& Mesh)
{
	FString Root = Bundle.Settings.ContentRoot;
	if (Mesh.bLibrary)
	{
		Root = FPaths::GetPath(Root) + TEXT("/Library");
	}
	FString Folder = Mesh.Folder;
	Folder.RemoveFromStart(TEXT("/"));
	Folder.RemoveFromEnd(TEXT("/"));
	return Folder.IsEmpty() ? Root + TEXT("/") + Mesh.Asset : Root + TEXT("/") + Folder + TEXT("/") + Mesh.Asset;
}

void BuildLinkMeshes(const FLinkBundle& Bundle, const TSet<FString>& Wanted, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps)
{
	TArray<TUniquePtr<FPending>> Batch;
	int64 BatchBytes = 0;
	const int64 Cap = FMath::Max<int64>(Bundle.Settings.BatchMegabytes, 256) * 1024 * 1024;

	for (const FLinkMesh& Source : Bundle.Meshes)
	{
		if (Wanted.Num() > 0 && !Wanted.Contains(Source.Id))
		{
			continue;
		}
		const double Start = FPlatformTime::Seconds();
		FLinkMeshResult Failed;
		Failed.Id = Source.Id;
		Failed.State = TEXT("failed");

		const FString PackagePath = LinkMeshPackagePath(Bundle, Source);
		const FString ObjectPath = PackagePath + TEXT(".") + Source.Asset;
		const FString SettingsKey = SettingsKeyOf(Bundle, Source);
		UStaticMesh* Existing = LoadObject<UStaticMesh>(nullptr, *ObjectPath, nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (Existing && HasTag(Existing, SourceTag, Source.Hash) && HasTag(Existing, SettingsTag, SettingsKey)
			&& Existing->GetNumSourceModels() > 0)
		{
			FLinkMeshResult Cached;
			Cached.Id = Source.Id;
			Cached.State = TEXT("cached");
			Cached.Ms = static_cast<int32>((FPlatformTime::Seconds() - Start) * 1000.0);
			Results.Add(Cached);
			continue;
		}

		TUniquePtr<FPending> Pending = MakeUnique<FPending>();
		Pending->Source = &Source;
		Pending->Start = Start;
		Pending->SettingsKey = SettingsKey;
		bool bHasUv1 = false, bHasTangents = false, bBigUv = false;
		FString Error;
		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_read"));
			TArray64<uint8> File;
			if (!FFileHelper::LoadFileToArray(File, *Bundle.Resolve(Source.File)))
			{
				Failed.Message = FString::Printf(TEXT("The mesh file %s could not be read."), *Source.File);
			}
			else if (!MakeDescription(Bundle, Source, File, *Pending, bHasUv1, bHasTangents, bBigUv, Error))
			{
				Failed.Message = Error.IsEmpty() ? TEXT("The mesh has no usable triangles.") : Error;
			}
			BatchBytes += File.Num() * 4;
		}
		if (!Failed.Message.IsEmpty())
		{
			Failed.Ms = static_cast<int32>((FPlatformTime::Seconds() - Start) * 1000.0);
			Results.Add(Failed);
			continue;
		}

		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_prepare"));
			UPackage* Package = CreatePackage(*PackagePath);
			Pending->bExisted = Existing != nullptr;
			UStaticMesh* Mesh = Existing ? Existing : NewObject<UStaticMesh>(Package, FName(*Source.Asset), RF_Public | RF_Standalone | RF_Transactional);
			Pending->Mesh = TStrongObjectPtr<UStaticMesh>(Mesh);
			SetMeshSettings(Mesh, Bundle, Source, bHasUv1, bHasTangents, bBigUv);
		}
		Batch.Add(MoveTemp(Pending));

		if (BatchBytes >= Cap)
		{
			BuildBatch(Bundle, Batch, Results, Steps);
			BatchBytes = 0;
			FLinkStepTimer Timer(Steps, TEXT("collect_garbage"));
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
	}
	BuildBatch(Bundle, Batch, Results, Steps);
}
