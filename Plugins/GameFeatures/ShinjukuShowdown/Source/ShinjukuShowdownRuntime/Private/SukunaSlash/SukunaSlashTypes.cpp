#include "SukunaSlash/SukunaSlashTypes.h"

#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SukunaSlash/SliceableBuildingActor.h"
#include "SukunaSlash/SliceableBuildingProfile.h"
#include "SukunaSlash/SliceableWorldDestructionManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SukunaSlashTypes)

void FBoundedSliceRequest::QuantizeInPlace()
{
	// 严格复刻与 NetSerialize 完全一致的量化往返，保证服务端与客户端输入比特等价
	TArray<uint8> TempBytes;
	TempBytes.Reserve(32);

	bool bWriteSuccess = false;
	FMemoryWriter Writer(TempBytes);
	NetSerialize(Writer, nullptr, bWriteSuccess);

	if (bWriteSuccess)
	{
		bool bReadSuccess = false;
		FMemoryReader Reader(TempBytes);
		NetSerialize(Reader, nullptr, bReadSuccess);
	}
}

bool FBoundedSliceRequest::IsValid() const
{
	if (HalfWidthCm == 0 || DepthCm == 0)
	{
		return false;
	}

	const FVector Normal = FVector(LocalPlaneNormal);
	const FVector Forward = FVector(LocalCutForward);
	if (Normal.IsNearlyZero() || Forward.IsNearlyZero())
	{
		return false;
	}

	// 法线与穿透方向不能共线，否则无法张成有界刀面平面
	const FVector Right = FVector::CrossProduct(Normal.GetSafeNormal(), Forward.GetSafeNormal());
	return !Right.IsNearlyZero(1e-3);
}

bool FBoundedSliceRequest::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bool bSuccess = true;
	bSuccess &= LocalPlaneOrigin.NetSerialize(Ar, Map, bOutSuccess);
	bSuccess &= LocalPlaneNormal.NetSerialize(Ar, Map, bOutSuccess);
	bSuccess &= LocalCutForward.NetSerialize(Ar, Map, bOutSuccess);

	Ar << HalfWidthCm;
	Ar << DepthCm;
	Ar << ShearSlideSpeed;
	Ar << SeparationSpeed;

	bOutSuccess = bSuccess && !Ar.IsError();
	return bOutSuccess;
}

void FSliceOperationRecord::PostReplicatedAdd(const FSliceOperationLog& InArraySerializer)
{
	if (ASliceableBuildingActor* Building = InArraySerializer.OwnerBuilding.Get())
	{
		Building->NotifyOperationLogUpdated();
	}
}

void FSliceOperationRecord::PostReplicatedChange(const FSliceOperationLog& InArraySerializer)
{
	if (ASliceableBuildingActor* Building = InArraySerializer.OwnerBuilding.Get())
	{
		Building->NotifyOperationLogUpdated();
	}
}

void FWorldDestructionEventRecord::PostReplicatedAdd(const FWorldDestructionLog& InArraySerializer)
{
	if (ASliceableWorldDestructionManager* Manager = InArraySerializer.OwnerManager.Get())
	{
		Manager->NotifyDestructionLogUpdated();
	}
}

void FWorldDestructionEventRecord::PostReplicatedChange(const FWorldDestructionLog& InArraySerializer)
{
	if (ASliceableWorldDestructionManager* Manager = InArraySerializer.OwnerManager.Get())
	{
		Manager->NotifyDestructionLogUpdated();
	}
}

FMeshSliceSolverConfig USliceableBuildingProfile::BuildSolverConfig(const int32 InCapMaterialID) const
{
	FMeshSliceSolverConfig Config;
	Config.MinInteractiveVolumeCm3 = MinInteractiveVolumeCm3;
	Config.MinInteractiveThicknessCm = MinInteractiveThicknessCm;
	Config.DegenerateVolumeCm3 = DegenerateVolumeCm3;
	Config.MaxSliceGeneration = MaxSliceGeneration;
	Config.AnchorHeightCm = AnchorHeightCm;
	Config.MinAnchorContactRatio = MinAnchorContactRatio;
	Config.bRequireUnanchoredPieceFromAnchoredSource = bRequireUnanchoredPieceFromAnchoredSource;
	Config.bAllowOpenSourceMeshFallback = bAllowOpenSourceMeshFallback;
	Config.CapMaterialID = InCapMaterialID;
	Config.CapUVWorldDimensionCm = CapUVWorldDimensionCm;
	Config.ConvexHullTargetFaceCount = ConvexHullTargetFaceCount;
	return Config;
}
