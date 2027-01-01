#include "LinkMeshes.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "HAL/PlatformMemory.h"
#include "DynamicRHI.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#include "PackageTools.h"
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
	const TCHAR* const LodsTag = TEXT("PlynthLinkLods");
	const TCHAR* const LibraryTag = TEXT("PlynthLibrary");

	// A mesh read and converted, waiting for its build.
	struct FPending
	{
		const FLinkMesh* Source = nullptr;
		TStrongObjectPtr<UStaticMesh> Mesh;
		TArray<FMeshDescription> Descriptions;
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
		FString Key = FString::Printf(TEXT("v2;nanite=%d;lightmap=%d;df=%d;translucent=%d;collision=%s;lods=%d;map=%d%d%d,%d%d%d,%g"),
			Bundle.Settings.bNanite ? 1 : 0, Bundle.Settings.bLightmapUvs ? 1 : 0, Bundle.Settings.bDistanceFields ? 1 : 0,
			Mesh.bTranslucent ? 1 : 0, *Mesh.Collision, Mesh.Lods, Bundle.Axis[0], Bundle.Axis[1], Bundle.Axis[2],
			Bundle.Sign[0], Bundle.Sign[1], Bundle.Sign[2], Bundle.Scale);
		// Plugins before the vertex colours were read built such a mesh without them, so it is built again once.
		if (Mesh.FindStream(TEXT("colour")))
		{
			Key += TEXT(";colour=1");
		}
		return Key;
	}

	bool HasTag(UStaticMesh* Mesh, const TCHAR* Key, const FString& Value)
	{
		return Mesh->GetOutermost()->GetMetaData().GetValue(Mesh, Key) == Value;
	}

	// The streams of one mesh file, read once and shared by every level of detail.
	struct FStreams
	{
		TArray<FVector3f> Positions, Normals;
		TArray<FVector4f> Tangents;
		TArray<FVector4f> Colours;
		TArray<FVector2f> Uv0, Uv1, Uv2;
		TArray<uint32> Indices;
		TArray<TArray<uint32>> LodIndices;
		TArray<int32> VertexSlot;
		bool bHasTangents = false;
		bool bHasUv1 = false;
		bool bHasUv2 = false;
		bool bHasColours = false;
		bool bBigUv = false;
	};

	// Reads the streams of a mesh. Returns false with a sentence in Error when one does not fit the file.
	bool ReadStreams(const FLinkBundle& Bundle, const FLinkMesh& Mesh, const TArray64<uint8>& File, FPending& Pending, FStreams& Out, FString& Error)
	{
		const FLinkStream* PositionStream = Mesh.FindStream(TEXT("position"));
		const FLinkStream* NormalStream = Mesh.FindStream(TEXT("normal"));
		const FLinkStream* IndexStream = Mesh.FindStream(TEXT("index"));
		if (!PositionStream || !NormalStream || !IndexStream)
		{
			Error = TEXT("The mesh lacks a position, normal or index stream.");
			return false;
		}
		if (!ReadStream(*PositionStream, File, Out.Positions) || !ReadStream(*NormalStream, File, Out.Normals)
			|| !ReadStream(*IndexStream, File, Out.Indices) || Out.Normals.Num() != Out.Positions.Num())
		{
			Error = TEXT("A stream does not fit the mesh file.");
			return false;
		}
		const int32 VertexCount = Out.Positions.Num();
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("tangent")))
		{
			Out.bHasTangents = ReadStream(*Stream, File, Out.Tangents) && Out.Tangents.Num() == VertexCount;
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("uv0")))
		{
			if (!ReadStream(*Stream, File, Out.Uv0) || Out.Uv0.Num() != VertexCount)
			{
				Error = TEXT("The uv0 stream does not fit the mesh file.");
				return false;
			}
			for (const FVector2f& Uv : Out.Uv0)
			{
				Out.bBigUv |= FMath::Abs(Uv.X) > 16.f || FMath::Abs(Uv.Y) > 16.f;
			}
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("uv1")))
		{
			Out.bHasUv1 = ReadStream(*Stream, File, Out.Uv1) && Out.Uv1.Num() == VertexCount;
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("uv2")))
		{
			Out.bHasUv2 = Out.bHasUv1 && ReadStream(*Stream, File, Out.Uv2) && Out.Uv2.Num() == VertexCount;
		}
		if (const FLinkStream* Stream = Mesh.FindStream(TEXT("colour")))
		{
			Out.bHasColours = ReadStream(*Stream, File, Out.Colours) && Out.Colours.Num() == VertexCount;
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

		// The bundle gives the slot ranges of the first level only. A distance version's triangles go to the slot
		// their vertices belong to in the first level.
		Out.VertexSlot.Init(0, VertexCount);
		for (int32 Slot = Mesh.Slots.Num() - 1; Slot >= 0; --Slot)
		{
			const int64 First = Mesh.Submeshes[Slot].X;
			const int64 Count = Mesh.Submeshes[Slot].Y;
			for (int64 At = First; At < First + Count && At < Out.Indices.Num(); ++At)
			{
				if (Out.Indices[At] < static_cast<uint32>(VertexCount))
				{
					Out.VertexSlot[Out.Indices[At]] = Slot;
				}
			}
		}
		for (int32 Lod = 1; Lod <= Mesh.Lods && Lod <= 9; ++Lod)
		{
			const FLinkStream* Stream = Mesh.FindStream(*FString::Printf(TEXT("lod%d_index"), Lod));
			TArray<uint32> Found;
			if (!Stream || !ReadStream(*Stream, File, Found) || Found.Num() % 3 != 0)
			{
				break;
			}
			Out.LodIndices.Add(MoveTemp(Found));
		}
		return true;
	}

	// Converts one level of the mesh into a mesh description in Unreal's space. Level 0 uses the bundle's slot ranges.
	bool FillDescription(const FLinkBundle& Bundle, const FLinkMesh& Mesh, const FStreams& Streams, int32 Level, FMeshDescription& Description, FString& Error)
	{
		const int32 VertexCount = Streams.Positions.Num();
		const TArray<uint32>& Indices = Level == 0 ? Streams.Indices : Streams.LodIndices[Level - 1];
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
		TVertexInstanceAttributesRef<FVector4f> ColourAttribute = Attributes.GetVertexInstanceColors();
		UvAttribute.SetNumChannels(Streams.bHasUv2 ? 3 : (Streams.bHasUv1 ? 2 : 1));

		const float Handedness = static_cast<float>(Bundle.MappingDeterminant());
		TMap<FVector3f, FVertexID> Welded;
		Welded.Reserve(VertexCount);
		TArray<FVertexID> VertexIds;
		TArray<FVertexInstanceID> InstanceIds;
		VertexIds.SetNumUninitialized(VertexCount);
		InstanceIds.SetNumUninitialized(VertexCount);
		for (int32 Index = 0; Index < VertexCount; ++Index)
		{
			const FVector3f Point = Bundle.MapPoint(Streams.Positions[Index], Bundle.Scale);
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
			NormalAttribute.Set(InstanceId, Bundle.MapPoint(Streams.Normals[Index], 1.0).GetSafeNormal());
			if (Streams.bHasTangents)
			{
				const FVector4f& Tangent = Streams.Tangents[Index];
				TangentAttribute.Set(InstanceId, Bundle.MapPoint(FVector3f(Tangent.X, Tangent.Y, Tangent.Z), 1.0).GetSafeNormal());
				SignAttribute.Set(InstanceId, Tangent.W * Handedness);
			}
			if (Streams.Uv0.Num() > 0)
			{
				UvAttribute.Set(InstanceId, 0, Streams.Uv0[Index]);
			}
			if (Streams.bHasUv1)
			{
				UvAttribute.Set(InstanceId, 1, Streams.Uv1[Index]);
			}
			if (Streams.bHasUv2)
			{
				UvAttribute.Set(InstanceId, 2, Streams.Uv2[Index]);
			}
			if (Streams.bHasColours)
			{
				// The mesh build turns the colour to sRGB as it stores it, and a material reads the stored bytes as they
				// are. Taking the sRGB away here makes the material read the numbers of the file.
				const FVector4f& Raw = Streams.Colours[Index];
				const auto Byte = [](float Value) { return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Value, 0.f, 1.f) * 255.f)); };
				const FLinearColor Linear(FColor(Byte(Raw.X), Byte(Raw.Y), Byte(Raw.Z), Byte(Raw.W)));
				ColourAttribute.Set(InstanceId, FVector4f(Linear.R, Linear.G, Linear.B, Linear.A));
			}
		}

		const bool bFlip = Bundle.MappingDeterminant() > 0;
		TArray<FPolygonGroupID> Groups;
		for (int32 Slot = 0; Slot < Mesh.Slots.Num(); ++Slot)
		{
			const FPolygonGroupID Group = Description.CreatePolygonGroup();
			Attributes.GetPolygonGroupMaterialSlotNames().Set(Group, FName(*Mesh.Slots[Slot]));
			Groups.Add(Group);
		}
		auto AddTriangle = [&](FPolygonGroupID Group, uint32 A, uint32 B, uint32 C) -> bool
		{
			if (A >= static_cast<uint32>(VertexCount) || B >= static_cast<uint32>(VertexCount) || C >= static_cast<uint32>(VertexCount))
			{
				Error = TEXT("An index points past the vertices.");
				return false;
			}
			if (bFlip)
			{
				Swap(B, C);
			}
			if (VertexIds[A] == VertexIds[B] || VertexIds[B] == VertexIds[C] || VertexIds[A] == VertexIds[C])
			{
				return true;
			}
			const FVertexInstanceID Corners[3] = { InstanceIds[A], InstanceIds[B], InstanceIds[C] };
			Description.CreateTriangle(Group, TArrayView<const FVertexInstanceID>(Corners, 3));
			return true;
		};
		if (Level == 0)
		{
			for (int32 Slot = 0; Slot < Mesh.Slots.Num(); ++Slot)
			{
				const int64 First = Mesh.Submeshes[Slot].X;
				const int64 Count = Mesh.Submeshes[Slot].Y;
				if (First < 0 || Count < 0 || Count % 3 != 0 || First + Count > Indices.Num())
				{
					Error = FString::Printf(TEXT("The submesh of slot %s does not fit the index stream."), *Mesh.Slots[Slot]);
					return false;
				}
				for (int64 At = First; At < First + Count; At += 3)
				{
					if (!AddTriangle(Groups[Slot], Indices[At], Indices[At + 1], Indices[At + 2]))
					{
						return false;
					}
				}
			}
		}
		else
		{
			for (int32 At = 0; At + 2 < Indices.Num(); At += 3)
			{
				const int32 Slot = Indices[At] < static_cast<uint32>(VertexCount) ? Streams.VertexSlot[Indices[At]] : 0;
				if (!AddTriangle(Groups[Slot], Indices[At], Indices[At + 1], Indices[At + 2]))
				{
					return false;
				}
			}
		}
		return Description.Triangles().Num() > 0;
	}

	// Converts every level of the mesh. A level that fails after the first is dropped with a note in the log.
	bool MakeDescriptions(const FLinkBundle& Bundle, const FLinkMesh& Mesh, const TArray64<uint8>& File, FPending& Pending,
		bool& bHasUv1, bool& bHasTangents, bool& bBigUv, FString& Error)
	{
		FStreams Streams;
		if (!ReadStreams(Bundle, Mesh, File, Pending, Streams, Error))
		{
			return false;
		}
		bHasUv1 = Streams.bHasUv1;
		bHasTangents = Streams.bHasTangents;
		bBigUv = Streams.bBigUv;
		Pending.Descriptions.AddDefaulted();
		if (!FillDescription(Bundle, Mesh, Streams, 0, Pending.Descriptions[0], Error))
		{
			return false;
		}
		for (int32 Level = 1; Level <= Streams.LodIndices.Num(); ++Level)
		{
			FMeshDescription& Description = Pending.Descriptions.AddDefaulted_GetRef();
			FString LodError;
			if (!FillDescription(Bundle, Mesh, Streams, Level, Description, LodError))
			{
				UE_LOG(LogTemp, Warning, TEXT("Plynth Link: %s level %d dropped: %s"), *Mesh.Asset, Level, *LodError);
				Pending.Descriptions.Pop();
				break;
			}
		}
		return true;
	}

	// The lightmap size of a mesh, by the rule of lod_rules.py: about 16 texels for each metre of the square root of its
	// box's surface, a power of two from 32 to 2048.
	int32 LightmapResolution(const FMeshDescription& Description)
	{
		const FVector Size = Description.ComputeBoundingBox().GetSize() / 100.0;
		const double Wanted = FMath::Sqrt(2.0 * (Size.X * Size.Y + Size.Y * Size.Z + Size.Z * Size.X)) * 16.0;
		int32 Resolution = 32;
		while (Resolution < Wanted && Resolution < 2048)
		{
			Resolution *= 2;
		}
		return Resolution;
	}

	void SetMeshSettings(UStaticMesh* Mesh, const FLinkBundle& Bundle, const FLinkMesh& Source, int32 Levels, bool bHasUv1, bool bHasTangents, bool bBigUv,
		const TMap<FName, TStrongObjectPtr<UMaterialInterface>>* Materials)
	{
		Mesh->SetNumSourceModels(Levels);
		// A mesh with a third UV set carries the marks of its window panes in the second, not a lightmap.
		const bool bLightmap = bHasUv1 && Bundle.Settings.bLightmapUvs && !Source.FindStream(TEXT("uv2"));
		static const float ScreenSizes[5] = { 1.0f, 0.5f, 0.25f, 0.1f, 0.05f };
		float Screen = 1.0f;
		for (int32 Level = 0; Level < Levels; ++Level)
		{
			FStaticMeshSourceModel& Model = Mesh->GetSourceModel(Level);
			FMeshBuildSettings& Build = Model.BuildSettings;
			Build.bRecomputeNormals = false;
			Build.bRecomputeTangents = !bHasTangents;
			Build.bUseMikkTSpace = true;
			Build.bGenerateLightmapUVs = false;
			Build.bUseFullPrecisionUVs = bBigUv;
			Build.DistanceFieldResolutionScale = Bundle.Settings.bDistanceFields ? 1.0f : 0.0f;
			// Floors and ceilings are single faces, so the full mesh's field counts from both sides. Set before the build: the
			// lightmaps step used to turn it on afterwards, and Unreal built every new mesh a second time.
			Build.bGenerateDistanceFieldAsIfTwoSided = Level == 0;
			Build.SrcLightmapIndex = bLightmap ? 1 : 0;
			Build.DstLightmapIndex = bLightmap ? 1 : 0;
			Screen = Level < 5 ? ScreenSizes[Level] : Screen * 0.5f;
			Model.ScreenSize.Default = Screen;
		}
		Mesh->SetLightMapCoordinateIndex(bLightmap ? 1 : 0);
		Mesh->SetAutoComputeLODScreenSize(false);

		// A mesh with a box or hulls answers traces with those. Set before the build, or Unreal first makes collision from every
		// triangle, which for a heavy sofa takes more memory than the sofa. The Python side changes it for detailed collision.
		if (Source.Collision != TEXT("none"))
		{
			if (!Mesh->GetBodySetup())
			{
				Mesh->CreateBodySetup();
			}
			if (UBodySetup* Body = Mesh->GetBodySetup())
			{
				Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
			}
		}

		FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
		Nanite.bEnabled = Bundle.Settings.bNanite && !Source.bTranslucent;
		Nanite.KeepPercentTriangles = 1.0f;
		Nanite.TrimRelativeError = 0.0f;
		if (Nanite.bEnabled)
		{
			// The same full fallback the Python side asks for, so it does not build the mesh a second time to get it.
			Nanite.FallbackTarget = ENaniteFallbackTarget::RelativeError;
			Nanite.FallbackRelativeError = 0.0f;
			Nanite.FallbackPercentTriangles = 1.0f;
		}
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
			if (!Kept && Materials)
			{
				if (const TStrongObjectPtr<UMaterialInterface>* Found = Materials->Find(FName(*Slot)))
				{
					Kept = Found->Get();
				}
			}
			Slots.Emplace(Kept, FName(*Slot), FName(*Slot));
		}
		Mesh->SetStaticMaterials(Slots);
	}

	// Fills the section table of the full mesh before its build, each section on the slot of its number, as the build does
	// by itself. The table is part of the name Unreal keeps a finished build under, so filling it only afterwards made
	// Unreal build every mesh a second time when it was loaded again. A mesh with an empty slot is left to the build.
	void PresetSectionInfos(UStaticMesh* Mesh, const FMeshDescription& Description)
	{
		for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
		{
			if (Description.GetNumPolygonGroupPolygons(Group) == 0)
			{
				return;
			}
		}
		for (int32 Section = 0; Section < Description.PolygonGroups().Num(); ++Section)
		{
			Mesh->GetSectionInfoMap().Set(0, Section, FMeshSectionInfo(Section));
		}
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

	// Starts the builds of a batch, all together in the background, or one after another when the bundle asks for that.
	void StartBatch(const FLinkBundle& Bundle, TArray<TUniquePtr<FPending>>& Batch, FLinkSteps& Steps)
	{
		TArray<UStaticMesh*> Meshes;
		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_build"));
			for (TUniquePtr<FPending>& Pending : Batch)
			{
				PresetSectionInfos(Pending->Mesh.Get(), Pending->Descriptions[0]);
			}
			if (Bundle.Settings.bBuildInParallel)
			{
				UStaticMesh::FCommitMeshDescriptionParams Commit;
				Commit.bMarkPackageDirty = false;
				Commit.bUseHashAsGuid = true;
				for (TUniquePtr<FPending>& Pending : Batch)
				{
					UStaticMesh* Mesh = Pending->Mesh.Get();
					for (int32 Level = 0; Level < Pending->Descriptions.Num(); ++Level)
					{
						Mesh->CreateMeshDescription(Level, MoveTemp(Pending->Descriptions[Level]));
					}
					Meshes.Add(Mesh);
				}
				// Committing counts the corners of a mesh, which for heavy furniture is most of the work here. The engine allows it
				// on any thread as long as each mesh stays on one.
				ParallelFor(Meshes.Num(), [&](int32 Index)
				{
					for (int32 Level = 0; Level < Batch[Index]->Descriptions.Num(); ++Level)
					{
						Meshes[Index]->CommitMeshDescription(Level, Commit);
					}
				}, EParallelForFlags::Unbalanced);
				for (UStaticMesh* Mesh : Meshes)
				{
					Mesh->MarkPackageDirty();
				}
				UStaticMesh::FBuildParameters Parameters;
				Parameters.bInSilent = true;
				UStaticMesh::BatchBuild(Meshes, Parameters);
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
					for (const FMeshDescription& Description : Pending->Descriptions)
					{
						Descriptions.Add(&Description);
					}
					Pending->Mesh->BuildFromMeshDescriptions(Descriptions, Params);
				}
			}
		}
	}

	// Waits for the builds of a started batch, then gives each mesh its collision and tags and notes the result.
	void FinishBatch(const FLinkBundle& Bundle, TArray<TUniquePtr<FPending>>& Batch, double Start, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps,
					 const TMap<FName, FString>& Tags)
	{
		const bool bTogether = Bundle.Settings.bBuildInParallel;
		if (bTogether)
		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_build"));
			TArray<UStaticMesh*> Meshes;
			for (const TUniquePtr<FPending>& Pending : Batch)
			{
				Meshes.Add(Pending->Mesh.Get());
			}
			FStaticMeshCompilingManager::Get().FinishCompilation(Meshes);
			for (UStaticMesh* Mesh : Meshes)
			{
				SetSectionInfos(Mesh);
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
				FMetaData& Meta = Mesh->GetOutermost()->GetMetaData();
				Meta.SetValue(Mesh, SourceTag, *Pending.Source->Hash);
				Meta.SetValue(Mesh, SettingsTag, *Pending.SettingsKey);
				// Tagged before the save, or the send would load and save every mesh again only for this.
				if (!Pending.Source->LibraryAsset.IsEmpty())
				{
					Meta.SetValue(Mesh, LibraryTag, *(TEXT("asset:") + Pending.Source->LibraryAsset));
				}
				else
				{
					for (const TPair<FName, FString>& Tag : Tags)
					{
						Meta.SetValue(Mesh, Tag.Key, *Tag.Value);
					}
				}
				Mesh->MarkPackageDirty();
				if (!Pending.bExisted)
				{
					FAssetRegistryModule::AssetCreated(Mesh);
				}
				for (int32 Level = 0; Level < Pending.Descriptions.Num(); ++Level)
				{
					Mesh->ClearMeshDescription(Level);
				}
				Meta.SetValue(Mesh, LodsTag, *FString::FromInt(Pending.Descriptions.Num() - 1));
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

void EndFramesNow()
{
	if (!GIsRHIInitialized)
	{
		return;
	}
	// The graphics layer keeps what was let go for a few frames, in case the card still draws it.
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		ENQUEUE_RENDER_COMMAND(PlynthEndFrame)([](FRHICommandListImmediate& RHICmdList)
		{
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThreadFlushResources);
			RHICmdList.EndFrame();
		});
		FlushRenderingCommands();
	}
}

void FinishMeshes(const TArray<UPackage*>& Packages)
{
	TArray<UObject*> Meshes;
	for (UPackage* Package : Packages)
	{
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Package->FindAssetInPackage()))
		{
			Meshes.Add(Mesh);
		}
	}
	// The distance field starts when a mesh is built, and the surface cards when its distance field is done.
	for (int32 Round = 0; Round < 2 && !Meshes.IsEmpty(); ++Round)
	{
		FAssetCompilingManager::Get().FinishCompilationForObjects(Meshes);
	}
}

void FreeUnusedAssets(const TArray<UPackage*>& Packages)
{
	FinishMeshes(Packages);
	// A saved asset is kept alive by its standalone flag; without it, collecting garbage frees what nothing uses.
	TArray<TWeakObjectPtr<UObject>> Assets;
	for (UPackage* Package : Packages)
	{
		TArray<UObject*> Inside;
		GetObjectsWithOuter(Package, Inside, false);
		for (UObject* Object : Inside)
		{
			if (Object->HasAnyFlags(RF_Standalone))
			{
				Object->ClearFlags(RF_Standalone);
				Assets.Add(Object);
			}
		}
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	// An asset something still uses gets its flag back, or its next save would lose it.
	for (const TWeakObjectPtr<UObject>& Weak : Assets)
	{
		if (UObject* Object = Weak.Get())
		{
			Object->SetFlags(RF_Standalone);
		}
	}
	EndFramesNow();
}

void BuildLinkMeshes(const FLinkBundle& Bundle, const TSet<FString>& Wanted, TArray<FLinkMeshResult>& Results, FLinkSteps& Steps,
					 TArray<FLinkBatch>& Batches, const FLinkSlotMaterials& Materials,
					 const TMap<FName, FString>& Tags, bool bKeepLoaded)
{
	TArray<TUniquePtr<FPending>> Batch;
	TArray<FString> BatchPackages;
	uint64 BatchEstimate = 0;
	int64 BatchTriangles = 0;
	const uint64 Budget = static_cast<uint64>(FMath::Max<int64>(Bundle.Settings.BatchMegabytes, 256)) * 1024 * 1024;

	// The batches whose builds run in the background, oldest first. The next one starts while an older one is finished, saved
	// and unloaded, so one slow mesh does not keep the other cores waiting.
	struct FRunning
	{
		TArray<TUniquePtr<FPending>> Meshes;
		TArray<FString> Packages;
		FLinkBatch Report;
		double Start = 0.0;
	};
	TArray<FRunning> Running;
	uint64 RunningEstimate = 0;

	// Finishes the oldest running batch, notes its memory, then saves and unloads it, so the editor stays small.
	const auto FinishOldest = [&]()
	{
		FRunning Done = MoveTemp(Running[0]);
		Running.RemoveAt(0);
		FinishBatch(Bundle, Done.Meshes, Done.Start, Results, Steps, Tags);
		const FPlatformMemoryStats After = FPlatformMemory::GetStats();
		Done.Report.UsedAfter = After.UsedPhysical;
		Done.Report.PeakBytes = After.PeakUsedPhysical;
		RunningEstimate -= Done.Report.EstimateBytes;
		if (bKeepLoaded)
		{
			Batches.Add(Done.Report);
			return;
		}
		FLinkStepTimer Timer(Steps, TEXT("release_memory"));
		TArray<UPackage*> Packages;
		for (const FString& Name : Done.Packages)
		{
			if (UPackage* Package = FindPackage(nullptr, *Name))
			{
				Packages.Add(Package);
			}
		}
		UEditorLoadingAndSavingUtils::SavePackages(Packages, true);
		FreeUnusedAssets(Packages);
		Done.Report.bReleased = true;
		Done.Report.Ms = static_cast<int32>((FPlatformTime::Seconds() - Done.Start) * 1000.0);
		Batches.Add(Done.Report);
	};

	// Finishes everything that runs and collects garbage.
	const auto Release = [&]()
	{
		while (!Running.IsEmpty())
		{
			FinishOldest();
		}
		if (!bKeepLoaded)
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
	};

	// True when a build of this size fits beside the running ones: in the share of memory builds may take together, and
	// above the free floor.
	const auto Fits = [&](uint64 Estimate)
	{
		return RunningEstimate + Estimate <= Budget * kLinkBatchesTogether
			&& FPlatformMemory::GetStats().AvailablePhysical >= kLinkFreeFloorBytes + RunningEstimate + Estimate;
	};

	// Starts what is waiting, after finishing older batches until it fits beside the rest.
	const auto Flush = [&]()
	{
		if (Batch.IsEmpty())
		{
			return;
		}
		while (!Running.IsEmpty() && !Fits(BatchEstimate))
		{
			FinishOldest();
		}
		FRunning& Next = Running.AddDefaulted_GetRef();
		Next.Start = FPlatformTime::Seconds();
		Next.Report.Meshes = Batch.Num();
		Next.Report.Triangles = BatchTriangles;
		Next.Report.EstimateBytes = BatchEstimate;
		Next.Report.UsedBefore = FPlatformMemory::GetStats().UsedPhysical;
		Next.Meshes = MoveTemp(Batch);
		Next.Packages = MoveTemp(BatchPackages);
		RunningEstimate += BatchEstimate;
		StartBatch(Bundle, Next.Meshes, Steps);
		Batch.Reset();
		BatchPackages.Reset();
		BatchEstimate = 0;
		BatchTriangles = 0;
	};

	// Pass one: the meshes whose asset already holds their hash are done; the others wait for a build.
	struct FTodo
	{
		const FLinkMesh* Source = nullptr;
		UStaticMesh* Existing = nullptr;
		FString PackagePath;
		FString SettingsKey;
		uint64 Estimate = 0;
		double Start = 0.0;
	};
	TArray<FTodo> Todo;
	for (const FLinkMesh& Source : Bundle.Meshes)
	{
		if (Wanted.Num() > 0 && !Wanted.Contains(Source.Id))
		{
			continue;
		}
		const double Start = FPlatformTime::Seconds();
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
		FTodo Item;
		Item.Source = &Source;
		Item.Existing = Existing;
		Item.PackagePath = PackagePath;
		Item.SettingsKey = SettingsKey;
		Item.Estimate = static_cast<uint64>(FMath::Max<int64>(Source.Triangles, 1)) * kLinkBytesPerTriangle;
		Item.Start = Start;
		Todo.Add(MoveTemp(Item));
	}

	// Pass two: a window of meshes is read and turned into mesh descriptions side by side on every core, the window as
	// large as the batch budget allows, then each is made and gated one after another and the window is built.
	struct FRead
	{
		TUniquePtr<FPending> Pending;
		bool bHasUv1 = false, bHasTangents = false, bBigUv = false;
		FString Error;
		bool bOk = false;
	};
	const auto WindowEnd = [&](int32 First, uint64& Window)
	{
		int32 End = First;
		Window = 0;
		while (End < Todo.Num() && (End == First || (Window + Todo[End].Estimate <= Budget && End - First < 64)))
		{
			Window += Todo[End].Estimate;
			++End;
		}
		return End;
	};
	const auto ReadWindow = [&Todo, &Bundle](int32 First, int32 End)
	{
		TArray<FRead> Reads;
		Reads.SetNum(End - First);
		ParallelFor(End - First, [&](int32 Index)
		{
			const FTodo& Item = Todo[First + Index];
			FRead& Read = Reads[Index];
			Read.Pending = MakeUnique<FPending>();
			Read.Pending->Source = Item.Source;
			Read.Pending->Start = Item.Start;
			Read.Pending->SettingsKey = Item.SettingsKey;
			TArray64<uint8> File;
			if (!FFileHelper::LoadFileToArray(File, *Bundle.Resolve(Item.Source->File)))
			{
				Read.Error = FString::Printf(TEXT("The mesh file %s could not be read."), *Item.Source->File);
			}
			else if (MakeDescriptions(Bundle, *Item.Source, File, *Read.Pending, Read.bHasUv1, Read.bHasTangents, Read.bBigUv, Read.Error))
			{
				Read.bOk = true;
			}
			else if (Read.Error.IsEmpty())
			{
				Read.Error = TEXT("The mesh has no usable triangles.");
			}
		}, EParallelForFlags::Unbalanced);
		return Reads;
	};
	// The window after the one being built is read in the background when both fit above the free floor.
	TFuture<TArray<FRead>> Ahead;
	int32 Next = 0;
	while (Next < Todo.Num())
	{
		uint64 Window = 0;
		const int32 End = WindowEnd(Next, Window);
		TArray<FRead> Reads;
		{
			FLinkStepTimer Timer(Steps, TEXT("mesh_read"));
			Reads = Ahead.IsValid() ? Ahead.Consume() : ReadWindow(Next, End);
		}
		if (End < Todo.Num())
		{
			uint64 Following = 0;
			const int32 Last = WindowEnd(End, Following);
			if (FPlatformMemory::GetStats().AvailablePhysical >= kLinkFreeFloorBytes + Window + Following)
			{
				Ahead = Async(EAsyncExecution::Thread, [&ReadWindow, End, Last]() { return ReadWindow(End, Last); });
			}
		}
		for (int32 Index = 0; Index < Reads.Num(); ++Index)
		{
			const FTodo& Item = Todo[Next + Index];
			const FLinkMesh& Source = *Item.Source;
			FRead& Read = Reads[Index];
			FLinkMeshResult Failed;
			Failed.Id = Source.Id;
			Failed.State = TEXT("failed");
			if (!Read.bOk)
			{
				Failed.Message = Read.Error;
				Failed.Ms = static_cast<int32>((FPlatformTime::Seconds() - Item.Start) * 1000.0);
				Results.Add(Failed);
				continue;
			}
			// The memory gate: never start a build that the estimate says would cross the free floor.
			bool bLarge = Item.Estimate >= Budget / 2;
			if (!Batch.IsEmpty()
				&& (bLarge || BatchEstimate + Item.Estimate > Budget
					|| FPlatformMemory::GetStats().AvailablePhysical < kLinkFreeFloorBytes + BatchEstimate + Item.Estimate))
			{
				Flush();
			}
			if (FPlatformMemory::GetStats().AvailablePhysical < kLinkFreeFloorBytes + Item.Estimate)
			{
				Release();
				// With everything released a mesh is built on its own, below the floor too, as long as the PC can hold it.
				const FPlatformMemoryStats Now = FPlatformMemory::GetStats();
				if (Now.AvailablePhysical < kLinkAloneFloorBytes + Item.Estimate / 2 || Now.AvailableVirtual < 2 * kLinkAloneFloorBytes + Item.Estimate)
				{
					Failed.Message = FString::Printf(TEXT("Not enough free memory to build %s: it needs about %llu MB and %llu MB are free. Close other programs and send again."),
						*Source.Asset, Item.Estimate / (1024 * 1024), Now.AvailablePhysical / (1024 * 1024));
					Failed.Ms = static_cast<int32>((FPlatformTime::Seconds() - Item.Start) * 1000.0);
					Results.Add(Failed);
					continue;
				}
				// Built at once, so nothing joins it.
				bLarge = bLarge || Now.AvailablePhysical < kLinkFreeFloorBytes + Item.Estimate;
			}
			{
				FLinkStepTimer Timer(Steps, TEXT("mesh_prepare"));
				UPackage* Package = CreatePackage(*Item.PackagePath);
				Read.Pending->bExisted = Item.Existing != nullptr;
				UStaticMesh* Mesh = Item.Existing ? Item.Existing : NewObject<UStaticMesh>(Package, FName(*Source.Asset), RF_Public | RF_Standalone | RF_Transactional);
				Read.Pending->Mesh = TStrongObjectPtr<UStaticMesh>(Mesh);
				SetMeshSettings(Mesh, Bundle, Source, Read.Pending->Descriptions.Num(), Read.bHasUv1, Read.bHasTangents, Read.bBigUv,
					Materials.Find(Item.PackagePath));
				if (Read.bHasUv1 && Bundle.Settings.bLightmapUvs && Mesh->GetLightMapCoordinateIndex() == 1)
				{
					Mesh->SetLightMapResolution(LightmapResolution(Read.Pending->Descriptions[0]));
				}
			}
			Batch.Add(MoveTemp(Read.Pending));
			BatchPackages.Add(Item.PackagePath);
			BatchEstimate += Item.Estimate;
			BatchTriangles += Source.Triangles;
			if (bLarge)
			{
				Flush();
			}
		}
		Flush();
		Next = End;
	}
	Flush();
	Release();
}
