#include "ChaosPipeline/ChaosFracturePipelineLibrary.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshEditorData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFracturePipelineLibrary)

FStaticMeshManifoldAuditReport UChaosFracturePipelineLibrary::AuditStaticMeshManifold(
	UStaticMesh* StaticMesh,
	const int32 LODIndex)
{
	return FStaticMeshManifoldAnalyzer::AnalyzeStaticMesh(StaticMesh, LODIndex);
}

float UChaosFracturePipelineLibrary::EncodeFractureTypeToU(
	const int32 FractureTypeId,
	const int32 FractureTypeBucketCount)
{
	const int32 SafeBuckets = FMath::Max(FractureTypeBucketCount, 1);
	const int32 ClampedId = FMath::Clamp(FractureTypeId, 0, SafeBuckets - 1);
	return (static_cast<float>(ClampedId) + 0.5f) / static_cast<float>(SafeBuckets);
}

int32 UChaosFracturePipelineLibrary::DecodeFractureTypeFromU(
	const float UValue,
	const int32 FractureTypeBucketCount)
{
	if (!FMath::IsFinite(UValue) || UValue < 0.0f)
	{
		return 0;
	}

	// 兼容外部 DCC（Blender/Houdini）直接在额外 UV.x 写入离散整数（1.0, 2.0, ...）的编码风格
	if (UValue >= 1.0f)
	{
		return FMath::FloorToInt(UValue);
	}

	const int32 SafeBuckets = FMath::Max(FractureTypeBucketCount, 1);
	const float ClampedU = FMath::Clamp(UValue, 0.0f, 0.99999f);
	return FMath::Clamp(FMath::FloorToInt(ClampedU * static_cast<float>(SafeBuckets)), 0, SafeBuckets - 1);
}

bool UChaosFracturePipelineLibrary::WriteFractureTypeToStaticMeshUV(
	UStaticMesh* StaticMesh,
	const int32 TargetUVChannel,
	const TMap<int32, int32>& MaterialIndexToFractureType,
	const int32 FractureTypeBucketCount,
	const int32 DefaultFractureType)
{
	if (!IsValid(StaticMesh) || TargetUVChannel < 1 || TargetUVChannel >= MAX_MESH_TEXTURE_COORDS_MD)
	{
		return false;
	}

	FStaticMeshEditorData& EditorData = StaticMesh->GetPartial<FStaticMeshEditorData>();
	FMeshDescription* MeshDesc = EditorData.GetMeshDescription(0);
	if (MeshDesc == nullptr)
	{
		return false;
	}

	FStaticMeshAttributes Attributes(*MeshDesc);
	TVertexInstanceAttributesRef<FVector2f> VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
	if (VertexInstanceUVs.GetNumChannels() <= TargetUVChannel)
	{
		VertexInstanceUVs.SetNumChannels(TargetUVChannel + 1);
	}

	for (const FPolygonID PolyID : MeshDesc->Polygons().GetElementIDs())
	{
		const FPolygonGroupID GroupID = MeshDesc->GetPolygonPolygonGroup(PolyID);
		const int32 MaterialIdx = GroupID.GetValue();
		const int32* MappedType = MaterialIndexToFractureType.Find(MaterialIdx);
		const int32 FractureTypeId = (MappedType != nullptr) ? *MappedType : DefaultFractureType;
		const FVector2f EncodedUV(EncodeFractureTypeToU(FractureTypeId, FractureTypeBucketCount), 0.5f);

		for (const FVertexInstanceID VertInstID : MeshDesc->GetPolygonPerimeterVertexInstances(PolyID))
		{
			VertexInstanceUVs.Set(VertInstID, TargetUVChannel, EncodedUV);
		}
	}

	EditorData.CommitMeshDescription(0);
	StaticMesh->MarkPackageDirty();
	return true;
}
