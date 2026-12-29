#include "ChaosPipeline/MultiMaterialFractureDataflowNodes.h"

#include "ChaosPipeline/ChaosFracturePipelineLibrary.h"
#include "Dataflow/DataflowCore.h"
#include "FractureEngineFracturing.h"
#include "FractureEngineMaterials.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionUVFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "Materials/MaterialInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiMaterialFractureDataflowNodes)

DEFINE_LOG_CATEGORY_STATIC(LogChaosMultiMaterialFracture, Log, All);

const FName FChaosMultiMaterialFractureCore::FractureTypeAttributeName(TEXT("FractureType"));

namespace MultiMaterialFractureInternal
{
	void RemoveUVChannelAt(FManagedArrayCollection& Collection, const int32 ChannelToRemove)
	{
		GeometryCollection::Facades::FCollectionUVFacade UVFacade(Collection);
		if (!UVFacade.IsValid())
		{
			return;
		}

		const int32 NumLayers = UVFacade.GetNumUVLayers();
		if (NumLayers <= 1)
		{
			return;
		}

		const int32 ResolvedChannel = (ChannelToRemove < 0) ? (NumLayers - 1) : ChannelToRemove;
		if (ResolvedChannel < 1 || ResolvedChannel >= NumLayers)
		{
			return;
		}

		// 将待移除通道之后的 UV 层依次前移一位，再缩减 UV 层总数
		for (int32 LayerIdx = ResolvedChannel; LayerIdx + 1 < NumLayers; ++LayerIdx)
		{
			TManagedArray<FVector2f>* DstLayer = UVFacade.FindUVLayer(LayerIdx);
			const TManagedArray<FVector2f>* SrcLayer = UVFacade.FindUVLayer(LayerIdx + 1);
			if (DstLayer != nullptr && SrcLayer != nullptr && DstLayer->Num() == SrcLayer->Num())
			{
				for (int32 VIdx = 0; VIdx < DstLayer->Num(); ++VIdx)
				{
					(*DstLayer)[VIdx] = (*SrcLayer)[VIdx];
				}
			}
		}

		UVFacade.SetNumUVLayers(NumLayers - 1);
	}

	int32 ResolveOrAppendMaterial(
		TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials,
		UMaterialInterface* TargetMaterial)
	{
		if (TargetMaterial == nullptr)
		{
			return 0;
		}

		const int32 ExistingIdx = InOutMaterials.IndexOfByKey(TargetMaterial);
		if (ExistingIdx != INDEX_NONE)
		{
			return ExistingIdx;
		}

		return InOutMaterials.Add(TargetMaterial);
	}

	FBox ComputeSelectionBounds(const FManagedArrayCollection& Collection, TConstArrayView<int32> TransformIndices)
	{
		FBox TotalBounds(ForceInit);

		const TManagedArray<FTransform3f>* Transforms = Collection.FindAttribute<FTransform3f>("Transform", FTransformCollection::TransformGroup);
		const TManagedArray<int32>* Parents = Collection.FindAttribute<int32>("Parent", FTransformCollection::TransformGroup);
		const TManagedArray<int32>* TransformToGeo = Collection.FindAttribute<int32>("TransformToGeometryIndex", FTransformCollection::TransformGroup);
		const TManagedArray<FBox>* GeoBounds = Collection.FindAttribute<FBox>("BoundingBox", FGeometryCollection::GeometryGroup);

		if (Transforms == nullptr || Parents == nullptr || TransformToGeo == nullptr || GeoBounds == nullptr)
		{
			return TotalBounds;
		}

		TArray<FTransform> GlobalMatrices;
		GeometryCollectionAlgo::GlobalMatrices(*Transforms, *Parents, GlobalMatrices);

		for (const int32 TransformIdx : TransformIndices)
		{
			if (!TransformToGeo->IsValidIndex(TransformIdx))
			{
				continue;
			}
			const int32 GeoIdx = (*TransformToGeo)[TransformIdx];
			if (!GeoBounds->IsValidIndex(GeoIdx) || !(*GeoBounds)[GeoIdx].IsValid)
			{
				continue;
			}
			const FTransform& GlobalTM = GlobalMatrices.IsValidIndex(TransformIdx) ? GlobalMatrices[TransformIdx] : FTransform::Identity;
			TotalBounds += (*GeoBounds)[GeoIdx].TransformBy(GlobalTM);
		}

		return TotalBounds;
	}

	void GenerateWoodSplinterSites(
		const FBox& GroupBounds,
		const FVector& StretchAxis,
		const float StretchScale,
		const int32 TargetSiteCount,
		const int32 RandomSeed,
		TArray<FVector>& OutSites)
	{
		OutSites.Reset();
		if (!GroupBounds.IsValid)
		{
			return;
		}

		const FVector SafeAxis = StretchAxis.IsNearlyZero() ? FVector::ForwardVector : StretchAxis.GetSafeNormal();
		FVector BasisU = FVector::ZeroVector;
		FVector BasisV = FVector::ZeroVector;
		SafeAxis.FindBestAxisVectors(BasisU, BasisV);

		const double SafeStretch = FMath::Clamp(static_cast<double>(StretchScale), 1.0, 20.0);
		const int32 SafeCount = FMath::Max(TargetSiteCount, 2);

		// 沿木纹主轴方向减少分段、在横截面方向加密分段，自然生成沿木纹延伸的细长木条碎块
		const int32 AlongAxisSegments = FMath::Max(1, FMath::RoundToInt(FMath::Pow(static_cast<double>(SafeCount) / (SafeStretch * SafeStretch), 1.0 / 3.0)));
		const int32 CrossSectionCount = FMath::Max(2, FMath::CeilToInt(static_cast<double>(SafeCount) / static_cast<double>(AlongAxisSegments)));

		const FVector Center = GroupBounds.GetCenter();
		const FVector Extent = GroupBounds.GetExtent();
		const double HalfAlong = FMath::Abs(FVector::DotProduct(SafeAxis, Extent)) * 0.9;
		const double HalfU = FMath::Abs(FVector::DotProduct(BasisU, Extent)) * 0.9;
		const double HalfV = FMath::Abs(FVector::DotProduct(BasisV, Extent)) * 0.9;

		FRandomStream Rand(RandomSeed);
		OutSites.Reserve(AlongAxisSegments * CrossSectionCount);

		for (int32 Seg = 0; Seg < AlongAxisSegments; ++Seg)
		{
			const double AlphaAlong = (AlongAxisSegments == 1)
				? 0.0
				: (-1.0 + 2.0 * ((static_cast<double>(Seg) + 0.5) / static_cast<double>(AlongAxisSegments)));
			for (int32 CrossIdx = 0; CrossIdx < CrossSectionCount; ++CrossIdx)
			{
				const double JitterAlong = Rand.FRandRange(-0.15, 0.15) / static_cast<double>(AlongAxisSegments);
				const double RandU = Rand.FRandRange(-1.0, 1.0) * HalfU;
				const double RandV = Rand.FRandRange(-1.0, 1.0) * HalfV;
				const FVector Candidate = Center
					+ SafeAxis * FMath::Clamp(AlphaAlong + JitterAlong, -0.98, 0.98) * HalfAlong
					+ BasisU * RandU
					+ BasisV * RandV;
				OutSites.Add(GroupBounds.GetClosestPointTo(Candidate));
			}
		}
	}

	void GenerateRadialShatterSites(
		const FBox& GroupBounds,
		const int32 TargetSiteCount,
		const int32 RandomSeed,
		TArray<FVector>& OutSites)
	{
		OutSites.Reset();
		if (!GroupBounds.IsValid)
		{
			return;
		}

		const FVector Center = GroupBounds.GetCenter();
		const FVector Size = GroupBounds.GetSize();

		// 选取最薄轴作为玻璃/饰板法线，其余两轴作为径向裂纹展开平面
		FVector PlaneAxisU = FVector::ForwardVector;
		FVector PlaneAxisV = FVector::UpVector;
		double RadiusU = Size.X * 0.5;
		double RadiusV = Size.Z * 0.5;
		if (Size.X <= Size.Y && Size.X <= Size.Z)
		{
			PlaneAxisU = FVector::RightVector;
			PlaneAxisV = FVector::UpVector;
			RadiusU = Size.Y * 0.5;
			RadiusV = Size.Z * 0.5;
		}
		else if (Size.Z <= Size.X && Size.Z <= Size.Y)
		{
			PlaneAxisU = FVector::ForwardVector;
			PlaneAxisV = FVector::RightVector;
			RadiusU = Size.X * 0.5;
			RadiusV = Size.Y * 0.5;
		}

		const int32 SafeCount = FMath::Max(TargetSiteCount, 4);
		const int32 NumRings = FMath::Clamp(FMath::RoundToInt(FMath::Sqrt(static_cast<double>(SafeCount) * 0.35)), 2, 8);
		const int32 SpokesPerRing = FMath::Max(3, FMath::CeilToInt(static_cast<double>(SafeCount) / static_cast<double>(NumRings)));

		FRandomStream Rand(RandomSeed);
		OutSites.Reserve(NumRings * SpokesPerRing + 1);
		OutSites.Add(Center);

		for (int32 Ring = 1; Ring <= NumRings; ++Ring)
		{
			const double RadiusFraction = FMath::Pow(static_cast<double>(Ring) / static_cast<double>(NumRings), 1.35) * 0.92;
			const double RingAngleOffset = Rand.FRandRange(0.0, UE_TWO_PI / static_cast<double>(SpokesPerRing));
			for (int32 Spoke = 0; Spoke < SpokesPerRing; ++Spoke)
			{
				const double Angle = RingAngleOffset + (UE_TWO_PI * static_cast<double>(Spoke)) / static_cast<double>(SpokesPerRing)
					+ Rand.FRandRange(-0.12, 0.12);
				const FVector Candidate = Center
					+ PlaneAxisU * (FMath::Cos(Angle) * RadiusU * RadiusFraction)
					+ PlaneAxisV * (FMath::Sin(Angle) * RadiusV * RadiusFraction);
				OutSites.Add(GroupBounds.GetClosestPointTo(Candidate));
			}
		}
	}
}

int32 FChaosMultiMaterialFractureCore::ExtractFractureTypesAndSplitTopology(
	FManagedArrayCollection& InOutCollection,
	const int32 SourceUVChannel,
	const int32 FractureTypeBucketCount,
	const bool bFallbackToMaterialIndex,
	const bool bRemoveSourceUVChannel,
	TArray<int32>& OutUniqueTypes)
{
	OutUniqueTypes.Reset();

	const int32 NumTransforms = InOutCollection.NumElements(FTransformCollection::TransformGroup);
	const int32 NumGeometries = InOutCollection.NumElements(FGeometryCollection::GeometryGroup);
	const int32 NumFaces = InOutCollection.NumElements(FGeometryCollection::FacesGroup);
	const int32 NumVertices = InOutCollection.NumElements(FGeometryCollection::VerticesGroup);
	if (NumTransforms <= 0 || NumGeometries <= 0 || NumFaces <= 0 || NumVertices <= 0)
	{
		return 0;
	}

	const GeometryCollection::Facades::FCollectionUVFacade SourceUVFacade(InOutCollection);
	const int32 NumUVLayers = SourceUVFacade.IsValid() ? SourceUVFacade.GetNumUVLayers() : 0;
	const int32 ResolvedUVChannel = (SourceUVChannel < 0) ? (NumUVLayers - 1) : SourceUVChannel;
	const bool bHasExtraUV = (ResolvedUVChannel >= 1) && (ResolvedUVChannel < NumUVLayers);
	const TManagedArray<FVector2f>* MarkerUVLayer = bHasExtraUV ? SourceUVFacade.FindUVLayer(ResolvedUVChannel) : nullptr;

	const TManagedArray<FIntVector>& Indices = InOutCollection.GetAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup);
	const TManagedArray<int32>& MaterialIDs = InOutCollection.GetAttribute<int32>("MaterialID", FGeometryCollection::FacesGroup);
	const TManagedArray<int32>& MaterialIndices = InOutCollection.GetAttribute<int32>("MaterialIndex", FGeometryCollection::FacesGroup);
	const TManagedArray<bool>& FaceVisible = InOutCollection.GetAttribute<bool>("Visible", FGeometryCollection::FacesGroup);
	const TManagedArray<bool>& FaceInternal = InOutCollection.GetAttribute<bool>("Internal", FGeometryCollection::FacesGroup);

	const TManagedArray<int32>& GeoTransformIndices = InOutCollection.GetAttribute<int32>("TransformIndex", FGeometryCollection::GeometryGroup);
	const TManagedArray<int32>& GeoFaceStarts = InOutCollection.GetAttribute<int32>("FaceStart", FGeometryCollection::GeometryGroup);
	const TManagedArray<int32>& GeoFaceCounts = InOutCollection.GetAttribute<int32>("FaceCount", FGeometryCollection::GeometryGroup);

	const TManagedArray<FVector3f>& SrcVertices = InOutCollection.GetAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const TManagedArray<FVector3f>& SrcNormals = InOutCollection.GetAttribute<FVector3f>("Normal", FGeometryCollection::VerticesGroup);
	const TManagedArray<FVector3f>& SrcTangentU = InOutCollection.GetAttribute<FVector3f>("TangentU", FGeometryCollection::VerticesGroup);
	const TManagedArray<FVector3f>& SrcTangentV = InOutCollection.GetAttribute<FVector3f>("TangentV", FGeometryCollection::VerticesGroup);
	const TManagedArray<FLinearColor>& SrcColors = InOutCollection.GetAttribute<FLinearColor>("Color", FGeometryCollection::VerticesGroup);

	// 1. 解析每个面对应的 Fracture_Type
	TArray<int32> FaceFractureTypes;
	FaceFractureTypes.SetNumZeroed(NumFaces);
	TSet<int32> UniqueTypeSet;

	auto DecodeFaceTypeFromUV = [&](const int32 FaceIdx) -> int32
	{
		if (MarkerUVLayer == nullptr)
		{
			return 0;
		}
		const FIntVector& Tri = Indices[FaceIdx];
		if (!MarkerUVLayer->IsValidIndex(Tri.X) || !MarkerUVLayer->IsValidIndex(Tri.Y) || !MarkerUVLayer->IsValidIndex(Tri.Z))
		{
			return 0;
		}
		const float AvgU = ((*MarkerUVLayer)[Tri.X].X + (*MarkerUVLayer)[Tri.Y].X + (*MarkerUVLayer)[Tri.Z].X) / 3.0f;
		return UChaosFracturePipelineLibrary::DecodeFractureTypeFromU(AvgU, FractureTypeBucketCount);
	};

	for (int32 FaceIdx = 0; FaceIdx < NumFaces; ++FaceIdx)
	{
		const int32 TypeId = bHasExtraUV
			? DecodeFaceTypeFromUV(FaceIdx)
			: (bFallbackToMaterialIndex ? FMath::Max(MaterialIDs[FaceIdx], 0) : 0);
		FaceFractureTypes[FaceIdx] = TypeId;
		UniqueTypeSet.Add(TypeId);
	}

	if (bHasExtraUV && UniqueTypeSet.Num() <= 1 && bFallbackToMaterialIndex)
	{
		TSet<int32> MatSet;
		for (int32 FaceIdx = 0; FaceIdx < NumFaces; ++FaceIdx)
		{
			MatSet.Add(FMath::Max(MaterialIDs[FaceIdx], 0));
		}
		if (MatSet.Num() > 1)
		{
			UniqueTypeSet = MoveTemp(MatSet);
			for (int32 FaceIdx = 0; FaceIdx < NumFaces; ++FaceIdx)
			{
				FaceFractureTypes[FaceIdx] = FMath::Max(MaterialIDs[FaceIdx], 0);
			}
		}
	}

	OutUniqueTypes = UniqueTypeSet.Array();
	OutUniqueTypes.Sort();

	// 2. 判断是否存在需要按材质拓扑拆分的混合几何节点
	bool bNeedsGeometrySplit = false;
	for (int32 GeoIdx = 0; GeoIdx < NumGeometries; ++GeoIdx)
	{
		const int32 FStart = GeoFaceStarts[GeoIdx];
		const int32 FCount = GeoFaceCounts[GeoIdx];
		if (FCount <= 0)
		{
			continue;
		}
		const int32 FirstType = FaceFractureTypes[FStart];
		for (int32 Offset = 1; Offset < FCount; ++Offset)
		{
			if (FaceFractureTypes[FStart + Offset] != FirstType)
			{
				bNeedsGeometrySplit = true;
				break;
			}
		}
		if (bNeedsGeometrySplit)
		{
			break;
		}
	}

	if (!bNeedsGeometrySplit)
	{
		TManagedArray<int32>& TransformFractureType = InOutCollection.HasAttribute(FractureTypeAttributeName, FTransformCollection::TransformGroup)
			? InOutCollection.ModifyAttribute<int32>(FractureTypeAttributeName, FTransformCollection::TransformGroup)
			: InOutCollection.AddAttribute<int32>(FractureTypeAttributeName, FTransformCollection::TransformGroup);
		TransformFractureType.Fill(0);

		int32 TaggedTransforms = 0;
		for (int32 GeoIdx = 0; GeoIdx < NumGeometries; ++GeoIdx)
		{
			const int32 OwnerTransformIdx = GeoTransformIndices[GeoIdx];
			const int32 FStart = GeoFaceStarts[GeoIdx];
			const int32 FCount = GeoFaceCounts[GeoIdx];
			if (TransformFractureType.IsValidIndex(OwnerTransformIdx) && FCount > 0)
			{
				TransformFractureType[OwnerTransformIdx] = FaceFractureTypes[FStart];
				++TaggedTransforms;
			}
		}

		if (bRemoveSourceUVChannel && bHasExtraUV)
		{
			MultiMaterialFractureInternal::RemoveUVChannelAt(InOutCollection, ResolvedUVChannel);
		}
		return TaggedTransforms;
	}

	// 3. 按 (原几何节点, FractureType) 重建干净的多材质分区 FGeometryCollection，保留原始层级与全部属性
	const TManagedArray<FTransform3f>& SrcTransforms = InOutCollection.GetAttribute<FTransform3f>("Transform", FTransformCollection::TransformGroup);
	const TManagedArray<int32>& SrcParents = InOutCollection.GetAttribute<int32>("Parent", FTransformCollection::TransformGroup);
	const TManagedArray<FString>& SrcBoneNames = InOutCollection.GetAttribute<FString>("BoneName", FTransformCollection::TransformGroup);
	const TManagedArray<int32>& SrcSimTypes = InOutCollection.GetAttribute<int32>("SimulationType", FTransformCollection::TransformGroup);

	FGeometryCollection Rebuilt;
	const int32 PreservedStart = Rebuilt.AddElements(NumTransforms, FTransformCollection::TransformGroup);
	check(PreservedStart == 0);
	for (int32 TIdx = 0; TIdx < NumTransforms; ++TIdx)
	{
		Rebuilt.Transform[TIdx] = SrcTransforms[TIdx];
		Rebuilt.Parent[TIdx] = SrcParents[TIdx];
		Rebuilt.BoneName[TIdx] = SrcBoneNames[TIdx];
		Rebuilt.SimulationType[TIdx] = SrcSimTypes[TIdx];
		Rebuilt.TransformToGeometryIndex[TIdx] = INDEX_NONE;
	}

	TManagedArray<int32>& RebuiltFractureTypes = Rebuilt.AddAttribute<int32>(FractureTypeAttributeName, FTransformCollection::TransformGroup);
	RebuiltFractureTypes.Fill(0);

	// 计算输出保留的 UV 通道索引列表
	TArray<int32> KeptUVChannels;
	for (int32 LayerIdx = 0; LayerIdx < NumUVLayers; ++LayerIdx)
	{
		if (bRemoveSourceUVChannel && bHasExtraUV && LayerIdx == ResolvedUVChannel)
		{
			continue;
		}
		KeptUVChannels.Add(LayerIdx);
	}
	if (KeptUVChannels.IsEmpty() && NumUVLayers > 0)
	{
		KeptUVChannels.Add(0);
	}

	TArray<const TManagedArray<FVector2f>*> SrcUVArrays;
	SrcUVArrays.Reserve(KeptUVChannels.Num());
	for (const int32 SrcLayerIdx : KeptUVChannels)
	{
		SrcUVArrays.Add(SourceUVFacade.FindUVLayer(SrcLayerIdx));
	}

	GeometryCollection::Facades::FCollectionUVFacade DstUVFacade(Rebuilt);
	if (!KeptUVChannels.IsEmpty())
	{
		DstUVFacade.SetNumUVLayers(KeptUVChannels.Num());
	}

	int32 SplitRigidCount = 0;

	for (int32 GeoIdx = 0; GeoIdx < NumGeometries; ++GeoIdx)
	{
		const int32 OwnerTransformIdx = GeoTransformIndices[GeoIdx];
		const int32 FStart = GeoFaceStarts[GeoIdx];
		const int32 FCount = GeoFaceCounts[GeoIdx];
		if (FCount <= 0)
		{
			continue;
		}

		TMap<int32, TArray<int32>> TypeToFaceIndices;
		for (int32 Offset = 0; Offset < FCount; ++Offset)
		{
			const int32 FaceIdx = FStart + Offset;
			TypeToFaceIndices.FindOrAdd(FaceFractureTypes[FaceIdx]).Add(FaceIdx);
		}

		TArray<int32> LocalTypes;
		TypeToFaceIndices.GetKeys(LocalTypes);
		LocalTypes.Sort();

		const bool bSplitThisGeo = (LocalTypes.Num() > 1);
		if (bSplitThisGeo && Rebuilt.SimulationType.IsValidIndex(OwnerTransformIdx))
		{
			Rebuilt.SimulationType[OwnerTransformIdx] = FGeometryCollection::ESimulationTypes::FST_Clustered;
		}

		for (const int32 TypeId : LocalTypes)
		{
			const TArray<int32>& GroupFaces = TypeToFaceIndices[TypeId];
			if (GroupFaces.IsEmpty())
			{
				continue;
			}

			int32 TargetTransformIdx = OwnerTransformIdx;
			if (bSplitThisGeo)
			{
				TargetTransformIdx = Rebuilt.AddElements(1, FTransformCollection::TransformGroup);
				Rebuilt.Transform[TargetTransformIdx] = FTransform3f::Identity;
				Rebuilt.Parent[TargetTransformIdx] = OwnerTransformIdx;
				Rebuilt.BoneName[TargetTransformIdx] = FString::Printf(TEXT("%s_MatType%d"), *SrcBoneNames[OwnerTransformIdx], TypeId);
				Rebuilt.SimulationType[TargetTransformIdx] = FGeometryCollection::ESimulationTypes::FST_Rigid;
				Rebuilt.TransformToGeometryIndex[TargetTransformIdx] = INDEX_NONE;
				RebuiltFractureTypes[TargetTransformIdx] = TypeId;
			}
			else
			{
				Rebuilt.SimulationType[TargetTransformIdx] = FGeometryCollection::ESimulationTypes::FST_Rigid;
				RebuiltFractureTypes[TargetTransformIdx] = TypeId;
			}

			// 仅拷贝该材质分区引用的顶点并重映射三角形索引
			TMap<int32, int32> SrcToDstVertMap;
			TArray<int32> OrderedSrcVerts;
			OrderedSrcVerts.Reserve(GroupFaces.Num() * 2);

			for (const int32 FaceIdx : GroupFaces)
			{
				const FIntVector& Tri = Indices[FaceIdx];
				const int32 TriVerts[3] = { Tri.X, Tri.Y, Tri.Z };
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (!SrcToDstVertMap.Contains(TriVerts[Corner]))
					{
						const int32 LocalV = OrderedSrcVerts.Add(TriVerts[Corner]);
						SrcToDstVertMap.Add(TriVerts[Corner], LocalV);
					}
				}
			}

			const int32 DstVertStart = Rebuilt.AddElements(OrderedSrcVerts.Num(), FGeometryCollection::VerticesGroup);
			const int32 DstFaceStart = Rebuilt.AddElements(GroupFaces.Num(), FGeometryCollection::FacesGroup);
			const int32 DstGeoIdx = Rebuilt.AddElements(1, FGeometryCollection::GeometryGroup);

			FBox LocalBounds(ForceInit);
			for (int32 LocalV = 0; LocalV < OrderedSrcVerts.Num(); ++LocalV)
			{
				const int32 SrcV = OrderedSrcVerts[LocalV];
				const int32 DstV = DstVertStart + LocalV;
				Rebuilt.Vertex[DstV] = SrcVertices[SrcV];
				Rebuilt.Normal[DstV] = SrcNormals[SrcV];
				Rebuilt.TangentU[DstV] = SrcTangentU[SrcV];
				Rebuilt.TangentV[DstV] = SrcTangentV[SrcV];
				Rebuilt.Color[DstV] = SrcColors[SrcV];
				Rebuilt.BoneMap[DstV] = TargetTransformIdx;
				LocalBounds += FVector(SrcVertices[SrcV]);

				for (int32 DstLayerIdx = 0; DstLayerIdx < SrcUVArrays.Num(); ++DstLayerIdx)
				{
					TManagedArray<FVector2f>* DstLayer = DstUVFacade.FindUVLayer(DstLayerIdx);
					if (DstLayer != nullptr && SrcUVArrays[DstLayerIdx] != nullptr && SrcUVArrays[DstLayerIdx]->IsValidIndex(SrcV))
					{
						(*DstLayer)[DstV] = (*SrcUVArrays[DstLayerIdx])[SrcV];
					}
				}
			}

			for (int32 LocalF = 0; LocalF < GroupFaces.Num(); ++LocalF)
			{
				const int32 SrcF = GroupFaces[LocalF];
				const int32 DstF = DstFaceStart + LocalF;
				const FIntVector& SrcTri = Indices[SrcF];
				Rebuilt.Indices[DstF] = FIntVector(
					DstVertStart + SrcToDstVertMap[SrcTri.X],
					DstVertStart + SrcToDstVertMap[SrcTri.Y],
					DstVertStart + SrcToDstVertMap[SrcTri.Z]);
				Rebuilt.Visible[DstF] = FaceVisible[SrcF];
				Rebuilt.MaterialIndex[DstF] = MaterialIndices[SrcF];
				Rebuilt.MaterialID[DstF] = MaterialIDs[SrcF];
				Rebuilt.Internal[DstF] = FaceInternal[SrcF];
			}

			Rebuilt.TransformIndex[DstGeoIdx] = TargetTransformIdx;
			Rebuilt.TransformToGeometryIndex[TargetTransformIdx] = DstGeoIdx;
			Rebuilt.VertexStart[DstGeoIdx] = DstVertStart;
			Rebuilt.VertexCount[DstGeoIdx] = OrderedSrcVerts.Num();
			Rebuilt.FaceStart[DstGeoIdx] = DstFaceStart;
			Rebuilt.FaceCount[DstGeoIdx] = GroupFaces.Num();
			Rebuilt.BoundingBox[DstGeoIdx] = LocalBounds;

			++SplitRigidCount;
		}
	}

	// 重建父子 Children 集合并回写至输出 Collection
	for (int32 TIdx = 0; TIdx < Rebuilt.Children.Num(); ++TIdx)
	{
		Rebuilt.Children[TIdx].Reset();
	}
	for (int32 TIdx = 0; TIdx < Rebuilt.Parent.Num(); ++TIdx)
	{
		const int32 ParentIdx = Rebuilt.Parent[TIdx];
		if (Rebuilt.Children.IsValidIndex(ParentIdx))
		{
			Rebuilt.Children[ParentIdx].Add(TIdx);
		}
	}

	// FGeometryCollection 内置成员通过外部属性指针绑定在栈对象上，必须经 CopyTo 深拷贝为 InOutCollection 自持有属性
	InOutCollection.Reset();
	Rebuilt.CopyTo(&InOutCollection);
	return SplitRigidCount;
}

int32 FChaosMultiMaterialFractureCore::ExecuteMultiMaterialFracture(
	FManagedArrayCollection& InOutCollection,
	TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials,
	const TConstArrayView<FChaosFractureMaterialPreset> Presets,
	UMaterialInterface* DefaultInternalMaterial,
	const int32 RandomSeed,
	const bool bRemoveSourceUVChannel,
	const int32 SourceUVChannelToRemove)
{
	const int32 NumTransforms = InOutCollection.NumElements(FTransformCollection::TransformGroup);
	if (NumTransforms <= 0)
	{
		return 0;
	}

	const TManagedArray<int32>* FractureTypeAttr = InOutCollection.FindAttribute<int32>(FractureTypeAttributeName, FTransformCollection::TransformGroup);
	const TManagedArray<int32>* SimTypes = InOutCollection.FindAttribute<int32>("SimulationType", FTransformCollection::TransformGroup);
	const TManagedArray<int32>* TransformToGeo = InOutCollection.FindAttribute<int32>("TransformToGeometryIndex", FTransformCollection::TransformGroup);
	if (SimTypes == nullptr || TransformToGeo == nullptr)
	{
		return 0;
	}

	// 按 FractureType 分桶收集待切割的刚体几何节点
	TMap<int32, TArray<int32>> TypeToTransformIndices;
	for (int32 TIdx = 0; TIdx < NumTransforms; ++TIdx)
	{
		if ((*SimTypes)[TIdx] != FGeometryCollection::ESimulationTypes::FST_Rigid || (*TransformToGeo)[TIdx] == INDEX_NONE)
		{
			continue;
		}
		const int32 TypeId = (FractureTypeAttr != nullptr && FractureTypeAttr->IsValidIndex(TIdx)) ? (*FractureTypeAttr)[TIdx] : 0;
		TypeToTransformIndices.FindOrAdd(TypeId).Add(TIdx);
	}

	TArray<int32> SortedTypes;
	TypeToTransformIndices.GetKeys(SortedTypes);
	SortedTypes.Sort();

	TMap<int32, const FChaosFractureMaterialPreset*> PresetMap;
	for (const FChaosFractureMaterialPreset& Preset : Presets)
	{
		PresetMap.Add(Preset.FractureTypeId, &Preset);
	}

	for (const int32 TypeId : SortedTypes)
	{
		const TArray<int32>& GroupTransforms = TypeToTransformIndices[TypeId];
		if (GroupTransforms.IsEmpty())
		{
			continue;
		}

		FChaosFractureMaterialPreset ActivePreset;
		ActivePreset.FractureTypeId = TypeId;
		if (const FChaosFractureMaterialPreset* const* FoundPreset = PresetMap.Find(TypeId))
		{
			ActivePreset = **FoundPreset;
		}

		UMaterialInterface* TargetInternalMat = (ActivePreset.InternalMaterial != nullptr)
			? ActivePreset.InternalMaterial.Get()
			: DefaultInternalMaterial;
		const int32 InternalMatID = MultiMaterialFractureInternal::ResolveOrAppendMaterial(InOutMaterials, TargetInternalMat);

		FDataflowTransformSelection GroupSelection;
		GroupSelection.InitializeFromCollection(InOutCollection, false);
		for (const int32 TIdx : GroupTransforms)
		{
			if (GroupSelection.IsValidIndex(TIdx))
			{
				GroupSelection.SetSelected(TIdx);
			}
		}

		const FBox GroupBounds = MultiMaterialFractureInternal::ComputeSelectionBounds(InOutCollection, GroupTransforms);
		const int32 GroupSeed = RandomSeed + TypeId * 997;
		int32 ResultGeoIndex = INDEX_NONE;

		FIslandSplitSettings SplitSettings;
		SplitSettings.bSplitIslands = true;
		SplitSettings.CloseVertexDistance = 1.0e-3;
		SplitSettings.VertexToSurfaceBridgeDistance = 0.0;

		switch (ActivePreset.Pattern)
		{
		case EChaosFractureMaterialPattern::UniformVoronoi:
		{
			FUniformFractureSettings Settings;
			Settings.Transform = FTransform::Identity;
			Settings.MinVoronoiSites = FMath::Max(ActivePreset.SiteCount, 2);
			Settings.MaxVoronoiSites = Settings.MinVoronoiSites;
			Settings.InternalMaterialID = InternalMatID;
			Settings.RandomSeed = GroupSeed;
			Settings.ChanceToFracture = 1.0f;
			Settings.GroupFracture = true;
			Settings.SplitIslands = true;
			Settings.Grout = 0.0f;
			Settings.NoiseSettings.Amplitude = ActivePreset.NoiseAmplitude;
			Settings.NoiseSettings.Frequency = ActivePreset.NoiseFrequency;
			Settings.NoiseSettings.Persistence = 0.5f;
			Settings.NoiseSettings.Lacunarity = 2.0f;
			Settings.NoiseSettings.Octaves = ActivePreset.OctaveNumber;
			Settings.NoiseSettings.PointSpacing = ActivePreset.PointSpacing;
			Settings.AddSamplesForCollision = false;
			Settings.CollisionSampleSpacing = 50.0f;

			ResultGeoIndex = FFractureEngineFracturing::UniformFracture(InOutCollection, GroupSelection, Settings);
			break;
		}
		case EChaosFractureMaterialPattern::WoodSplinter:
		{
			TArray<FVector> WoodSites;
			MultiMaterialFractureInternal::GenerateWoodSplinterSites(
				GroupBounds,
				ActivePreset.WoodStretchAxis,
				ActivePreset.WoodStretchScale,
				ActivePreset.SiteCount,
				GroupSeed,
				WoodSites);
			ResultGeoIndex = FFractureEngineFracturing::VoronoiFracture(
				InOutCollection,
				GroupSelection,
				MoveTemp(WoodSites),
				FTransform::Identity,
				GroupSeed,
				/*InChanceToFracture=*/1.0f,
				SplitSettings,
				/*InGrout=*/0.0f,
				ActivePreset.NoiseAmplitude,
				ActivePreset.NoiseFrequency,
				/*InPersistence=*/0.5f,
				/*InLacunarity=*/2.0f,
				ActivePreset.OctaveNumber,
				ActivePreset.PointSpacing,
				/*InAddSamplesForCollision=*/false,
				/*InCollisionSampleSpacing=*/50.0f);
			break;
		}
		case EChaosFractureMaterialPattern::RadialShatter:
		{
			TArray<FVector> RadialSites;
			MultiMaterialFractureInternal::GenerateRadialShatterSites(
				GroupBounds,
				ActivePreset.SiteCount,
				GroupSeed,
				RadialSites);
			ResultGeoIndex = FFractureEngineFracturing::VoronoiFracture(
				InOutCollection,
				GroupSelection,
				MoveTemp(RadialSites),
				FTransform::Identity,
				GroupSeed,
				/*InChanceToFracture=*/1.0f,
				SplitSettings,
				/*InGrout=*/0.0f,
				ActivePreset.NoiseAmplitude,
				ActivePreset.NoiseFrequency,
				/*InPersistence=*/0.5f,
				/*InLacunarity=*/2.0f,
				ActivePreset.OctaveNumber,
				ActivePreset.PointSpacing,
				/*InAddSamplesForCollision=*/false,
				/*InCollisionSampleSpacing=*/50.0f);
			break;
		}
		case EChaosFractureMaterialPattern::BrickGrid:
		{
			ResultGeoIndex = FFractureEngineFracturing::BrickCutter(
				InOutCollection,
				GroupSelection,
				GroupBounds,
				FTransform::Identity,
				EFractureBrickBondEnum::Dataflow_FractureBrickBond_Stretcher,
				ActivePreset.BrickLength,
				ActivePreset.BrickHeight,
				ActivePreset.BrickDepth,
				GroupSeed,
				/*InChanceToFracture=*/1.0f,
				SplitSettings,
				/*InGrout=*/0.0f,
				ActivePreset.NoiseAmplitude,
				ActivePreset.NoiseFrequency,
				/*InPersistence=*/0.5f,
				/*InLacunarity=*/2.0f,
				ActivePreset.OctaveNumber,
				ActivePreset.PointSpacing,
				/*InAddSamplesForCollision=*/false,
				/*InCollisionSampleSpacing=*/50.0f);
			break;
		}
		default:
			break;
		}

		if (ResultGeoIndex != INDEX_NONE)
		{
			FFractureEngineMaterials::SetMaterialOnGeometryAfter(
				InOutCollection,
				ResultGeoIndex,
				FFractureEngineMaterials::ETargetFaces::InternalFaces,
				InternalMatID);
			FGeometryCollection::ReindexMaterials(InOutCollection);
		}
	}

	if (bRemoveSourceUVChannel)
	{
		MultiMaterialFractureInternal::RemoveUVChannelAt(InOutCollection, SourceUVChannelToRemove);
	}

	// 统计切割后全部活跃叶碎块数
	int32 TotalRigidPieces = 0;
	const TManagedArray<int32>* FinalSimTypes = InOutCollection.FindAttribute<int32>("SimulationType", FTransformCollection::TransformGroup);
	const TManagedArray<int32>* FinalTransformToGeo = InOutCollection.FindAttribute<int32>("TransformToGeometryIndex", FTransformCollection::TransformGroup);
	if (FinalSimTypes != nullptr && FinalTransformToGeo != nullptr)
	{
		for (int32 TIdx = 0; TIdx < FinalSimTypes->Num(); ++TIdx)
		{
			if ((*FinalSimTypes)[TIdx] == FGeometryCollection::ESimulationTypes::FST_Rigid && (*FinalTransformToGeo)[TIdx] != INDEX_NONE)
			{
				++TotalRigidPieces;
			}
		}
	}

	UE_LOGF(LogChaosMultiMaterialFracture, Verbose,
		"Executed multi-material fracture across %d material group(s), generated %d total leaf pieces.",
		SortedTypes.Num(), TotalRigidPieces);

	return TotalRigidPieces;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FExtractFractureTypeFromUVDataflowNode::FExtractFractureTypeFromUVDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SourceUVChannel).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&FractureTypeBucketCount).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&DetectedFractureTypes);
}

void FExtractFractureTypeFromUVDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection) || Out->IsA(&DetectedFractureTypes))
	{
		FManagedArrayCollection WorkingCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const int32 InUVChannel = GetValue<int32>(Context, &SourceUVChannel);
		const int32 InBucketCount = GetValue<int32>(Context, &FractureTypeBucketCount);

		TArray<int32> UniqueTypes;
		FChaosMultiMaterialFractureCore::ExtractFractureTypesAndSplitTopology(
			WorkingCollection,
			InUVChannel,
			InBucketCount,
			bFallbackToMaterialIndex,
			bRemoveSourceUVChannel,
			UniqueTypes);

		SetValue(Context, MoveTemp(WorkingCollection), &Collection);
		SetValue(Context, MoveTemp(UniqueTypes), &DetectedFractureTypes);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMultiMaterialFractureDataflowNode::FMultiMaterialFractureDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Materials);
	RegisterInputConnection(&DefaultInternalMaterial).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&RandomSeed).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Materials, &Materials);
	RegisterOutputConnection(&TotalFracturedPieces);
}

void FMultiMaterialFractureDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection) || Out->IsA(&Materials) || Out->IsA(&TotalFracturedPieces))
	{
		FManagedArrayCollection WorkingCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		TArray<TObjectPtr<UMaterialInterface>> WorkingMaterials = GetValue<TArray<TObjectPtr<UMaterialInterface>>>(Context, &Materials);
		TObjectPtr<UMaterialInterface> InDefaultMat = GetValue<TObjectPtr<UMaterialInterface>>(Context, &DefaultInternalMaterial);
		const int32 InSeed = GetValue<int32>(Context, &RandomSeed);

		const int32 TotalPieces = FChaosMultiMaterialFractureCore::ExecuteMultiMaterialFracture(
			WorkingCollection,
			WorkingMaterials,
			MaterialPresets,
			InDefaultMat.Get(),
			InSeed,
			bRemoveExtraUVChannelAfterFracture,
			ExtraUVChannelIndex);

		SetValue(Context, MoveTemp(WorkingCollection), &Collection);
		SetValue(Context, MoveTemp(WorkingMaterials), &Materials);
		SetValue(Context, TotalPieces, &TotalFracturedPieces);
	}
}

namespace UE::ShinjukuShowdown::Dataflow
{
	void RegisterMultiMaterialFractureNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FExtractFractureTypeFromUVDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMultiMaterialFractureDataflowNode);
	}
}
