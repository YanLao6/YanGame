#include "SukunaSlash/ChaosDistanceFieldProxyComponent.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Materials/MaterialInterface.h"
#include "SukunaSlash/ChaosDistanceFieldProxyDataAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDistanceFieldProxyComponent)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDistanceFieldProxy, Log, All);

namespace ChaosDistanceFieldProxyConstants
{
	/** 标准单位立方体（/Engine/BasicShapes/Cube 与 SM_ChaosDFProxy_UnitCube）默认边长（cm）。 */
	constexpr double UnitBoxEdgeLengthCm = 100.0;
	/** 避免零厚度退化实例导致奇异变换矩阵的最小轴向尺寸（cm）。 */
	constexpr double MinAxisDimensionCm = 2.0;
}

UChaosDistanceFieldProxyComponent::UChaosDistanceFieldProxyComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetMobility(EComponentMobility::Movable);
}

void UChaosDistanceFieldProxyComponent::ExtractLeafChunkLocalBoxes(
	const UGeometryCollection* RestCollection,
	const float MinExtentCm,
	TArray<TPair<int32, FBox>>& OutLeafBoxes)
{
	OutLeafBoxes.Reset();
	if (RestCollection == nullptr)
	{
		return;
	}

	const TSharedPtr<const FGeometryCollection, ESPMode::ThreadSafe> GeoCollection = RestCollection->GetGeometryCollection();
	if (!GeoCollection.IsValid())
	{
		return;
	}

	const int32 NumTransforms = GeoCollection->NumElements(FTransformCollection::TransformGroup);
	if (NumTransforms <= 0)
	{
		return;
	}

	const TManagedArray<FTransform3f>& LocalTransforms = GeoCollection->Transform;
	const TManagedArray<int32>& Parents = GeoCollection->Parent;
	const TManagedArray<int32>& SimulationTypes = GeoCollection->SimulationType;
	const TManagedArray<int32>& TransformToGeometryIndex = GeoCollection->TransformToGeometryIndex;
	const TManagedArray<FBox>* TransformBoundsAttr = GeoCollection->FindAttribute<FBox>("BoundingBox", FTransformCollection::TransformGroup);
	const TManagedArray<FBox>* GeometryBoundsAttr = GeoCollection->FindAttribute<FBox>("BoundingBox", FGeometryCollection::GeometryGroup);

	TArray<FTransform> GlobalTransforms;
	GeometryCollectionAlgo::GlobalMatrices(LocalTransforms, Parents, GlobalTransforms);

	const double SafeMinExtent = FMath::Max(static_cast<double>(MinExtentCm), 1.0);
	OutLeafBoxes.Reserve(NumTransforms);

	for (int32 TransformIdx = 0; TransformIdx < NumTransforms; ++TransformIdx)
	{
		// 仅为一级的刚体叶节点（FST_Rigid）构建距离场代理，跳过父集群容器（FST_Clustered）与空节点
		if (SimulationTypes[TransformIdx] != FGeometryCollection::ESimulationTypes::FST_Rigid)
		{
			continue;
		}

		FBox BoneLocalBox(ForceInit);
		const int32 GeoIdx = TransformToGeometryIndex.IsValidIndex(TransformIdx) ? TransformToGeometryIndex[TransformIdx] : INDEX_NONE;
		if (GeometryBoundsAttr != nullptr && GeometryBoundsAttr->IsValidIndex(GeoIdx))
		{
			BoneLocalBox = (*GeometryBoundsAttr)[GeoIdx];
		}
		else if (TransformBoundsAttr != nullptr && TransformBoundsAttr->IsValidIndex(TransformIdx))
		{
			BoneLocalBox = (*TransformBoundsAttr)[TransformIdx];
		}

		if (!BoneLocalBox.IsValid)
		{
			continue;
		}

		const FTransform& ComponentSpaceTM = GlobalTransforms.IsValidIndex(TransformIdx) ? GlobalTransforms[TransformIdx] : FTransform::Identity;
		const FBox ComponentLocalBox = BoneLocalBox.TransformBy(ComponentSpaceTM);
		if (!ComponentLocalBox.IsValid)
		{
			continue;
		}

		const FVector BoxSize = ComponentLocalBox.GetSize();
		if (BoxSize.GetMax() < SafeMinExtent)
		{
			continue;
		}

		OutLeafBoxes.Emplace(TransformIdx, ComponentLocalBox);
	}
}

void UChaosDistanceFieldProxyComponent::ConfigureHiddenDistanceFieldISM(UInstancedStaticMeshComponent* ISMComp)
{
	if (!IsValid(ISMComp))
	{
		return;
	}

	ISMComp->SetMobility(EComponentMobility::Movable);
	ISMComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ISMComp->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	ISMComp->SetGenerateOverlapEvents(false);
	ISMComp->SetCanEverAffectNavigation(false);

	// 隐藏主通道与阴影渲染，但强制保留 DistanceField 与 Lumen 间接光照注入
	ISMComp->SetHiddenInGame(true);
	ISMComp->SetVisibility(true);
	ISMComp->SetCastShadow(false);
	ISMComp->bCastDynamicShadow = false;
	ISMComp->bCastStaticShadow = false;
	ISMComp->bAffectDistanceFieldLighting = true;
	ISMComp->bAffectDynamicIndirectLighting = true;
	ISMComp->bAffectIndirectLightingWhileHidden = true;
	ISMComp->bUseAttachParentBound = false;
	ISMComp->bReceivesDecals = false;
}

UInstancedStaticMeshComponent* UChaosDistanceFieldProxyComponent::FindOrCreateProxyISM(
	UStaticMesh* ProxyMesh,
	UMaterialInterface* MaterialOverride)
{
	if (!IsValid(ProxyMesh))
	{
		return nullptr;
	}

	for (UInstancedStaticMeshComponent* ExistingISM : ProxyISMComponents)
	{
		if (!IsValid(ExistingISM) || ExistingISM->GetStaticMesh() != ProxyMesh)
		{
			continue;
		}

		UMaterialInterface* ExistingMat = (ExistingISM->GetNumOverrideMaterials() > 0) ? ExistingISM->GetMaterial(0) : nullptr;
		if (ExistingMat == MaterialOverride)
		{
			return ExistingISM;
		}
	}

	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		return nullptr;
	}

	UInstancedStaticMeshComponent* NewISM = NewObject<UInstancedStaticMeshComponent>(OwnerActor);
	if (NewISM == nullptr)
	{
		return nullptr;
	}

	NewISM->SetStaticMesh(ProxyMesh);
	if (MaterialOverride != nullptr)
	{
		NewISM->SetMaterial(0, MaterialOverride);
	}
	ConfigureHiddenDistanceFieldISM(NewISM);
	NewISM->SetupAttachment(this);
	NewISM->SetRelativeTransform(FTransform::Identity);
	if (OwnerActor->GetWorld() != nullptr && IsRegistered())
	{
		NewISM->RegisterComponent();
	}

	ProxyISMComponents.Add(NewISM);
	return NewISM;
}

int32 UChaosDistanceFieldProxyComponent::RebuildFromRestCollection(
	const UGeometryCollection* RestCollection,
	UStaticMesh* DefaultUnitBoxMesh,
	const UChaosDistanceFieldProxyDataAsset* ProxyDataAsset,
	UMaterialInterface* DefaultMaterialOverride,
	const float MinChunkExtentCm,
	const EChaosDistanceFieldSyncMode SyncMode)
{
	ClearProxies();
	CurrentSyncMode = SyncMode;

	if (RestCollection == nullptr)
	{
		return 0;
	}

	UMaterialInterface* EffectiveDefaultMaterial = (ProxyDataAsset != nullptr && ProxyDataAsset->DefaultMaterialOverride != nullptr)
		? ProxyDataAsset->DefaultMaterialOverride.Get()
		: DefaultMaterialOverride;

	// 1. 若存在逐块自定义简化代理网格配置，按索引建表供优先匹配
	TMap<int32, const FChaosChunkDistanceFieldProxyEntry*> CustomEntryMap;
	if (ProxyDataAsset != nullptr)
	{
		CustomEntryMap.Reserve(ProxyDataAsset->ChunkProxyEntries.Num());
		for (const FChaosChunkDistanceFieldProxyEntry& Entry : ProxyDataAsset->ChunkProxyEntries)
		{
			if (Entry.TransformIndex != INDEX_NONE)
			{
				CustomEntryMap.Add(Entry.TransformIndex, &Entry);
			}
		}
	}

	// 2. 提取 RestCollection 全部有效一级叶碎块局部包围盒并实例化隐藏距离场代理
	TArray<TPair<int32, FBox>> LeafBoxes;
	ExtractLeafChunkLocalBoxes(RestCollection, MinChunkExtentCm, LeafBoxes);

	for (const TPair<int32, FBox>& LeafEntry : LeafBoxes)
	{
		const int32 TransformIdx = LeafEntry.Key;
		const FBox& LocalBox = LeafEntry.Value;

		UStaticMesh* ChosenMesh = DefaultUnitBoxMesh;
		UMaterialInterface* ChosenMat = EffectiveDefaultMaterial;
		FTransform InstanceLocalTM = FTransform::Identity;

		if (const FChaosChunkDistanceFieldProxyEntry* const* CustomEntryPtr = CustomEntryMap.Find(TransformIdx))
		{
			const FChaosChunkDistanceFieldProxyEntry* CustomEntry = *CustomEntryPtr;
			if (CustomEntry->ProxyMesh != nullptr)
			{
				ChosenMesh = CustomEntry->ProxyMesh;
				InstanceLocalTM = CustomEntry->LocalTransform;
			}
			else
			{
				const FVector Size = LocalBox.GetSize();
				const FVector SafeScale(
					FMath::Max(Size.X, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm,
					FMath::Max(Size.Y, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm,
					FMath::Max(Size.Z, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm);
				InstanceLocalTM = FTransform(FQuat::Identity, LocalBox.GetCenter(), SafeScale);
			}

			if (CustomEntry->MaterialOverride != nullptr)
			{
				ChosenMat = CustomEntry->MaterialOverride;
			}
		}
		else
		{
			const FVector Size = LocalBox.GetSize();
			const FVector SafeScale(
				FMath::Max(Size.X, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm,
				FMath::Max(Size.Y, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm,
				FMath::Max(Size.Z, ChaosDistanceFieldProxyConstants::MinAxisDimensionCm) / ChaosDistanceFieldProxyConstants::UnitBoxEdgeLengthCm);
			InstanceLocalTM = FTransform(FQuat::Identity, LocalBox.GetCenter(), SafeScale);
		}

		UInstancedStaticMeshComponent* TargetISM = FindOrCreateProxyISM(ChosenMesh, ChosenMat);
		if (!IsValid(TargetISM))
		{
			continue;
		}

		const FPrimitiveInstanceId NewInstanceId = TargetISM->AddInstanceById(InstanceLocalTM, /*bWorldSpace=*/false);
		if (!NewInstanceId.IsValid())
		{
			continue;
		}

		FChunkProxyBinding& Binding = ChunkBindings.Add(TransformIdx);
		Binding.ISMComponent = TargetISM;
		Binding.InstanceId = NewInstanceId;
		Binding.InitialLocalTransform = InstanceLocalTM;
		Binding.bActive = true;
		++ActiveProxyInstanceCount;
	}

	for (UInstancedStaticMeshComponent* ISMComp : ProxyISMComponents)
	{
		if (IsValid(ISMComp))
		{
			ISMComp->MarkRenderStateDirty();
		}
	}

	UE_LOGF(LogChaosDistanceFieldProxy, Verbose,
		"Rebuilt %d hidden distance-field chunk proxies across %d ISM(s) on %ls.",
		ActiveProxyInstanceCount, ProxyISMComponents.Num(), *GetNameSafe(GetOwner()));

	return ActiveProxyInstanceCount;
}

void UChaosDistanceFieldProxyComponent::NotifyChunksDetached(const TConstArrayView<int32> TransformIndices)
{
	if (TransformIndices.IsEmpty() || ActiveProxyInstanceCount <= 0)
	{
		return;
	}

	TMap<UInstancedStaticMeshComponent*, TArray<FPrimitiveInstanceId>> RemovalsByISM;

	for (const int32 TransformIdx : TransformIndices)
	{
		FChunkProxyBinding* Binding = ChunkBindings.Find(TransformIdx);
		if (Binding == nullptr || !Binding->bActive)
		{
			continue;
		}

		if (CurrentSyncMode == EChaosDistanceFieldSyncMode::HideOnDetach)
		{
			if (UInstancedStaticMeshComponent* ISMComp = Binding->ISMComponent.Get(); IsValid(ISMComp) && ISMComp->IsValidId(Binding->InstanceId))
			{
				RemovalsByISM.FindOrAdd(ISMComp).Add(Binding->InstanceId);
			}
			Binding->bActive = false;
			--ActiveProxyInstanceCount;
		}
	}

	for (TPair<UInstancedStaticMeshComponent*, TArray<FPrimitiveInstanceId>>& RemovalEntry : RemovalsByISM)
	{
		UInstancedStaticMeshComponent* ISMComp = RemovalEntry.Key;
		if (IsValid(ISMComp) && !RemovalEntry.Value.IsEmpty())
		{
			ISMComp->RemoveInstancesById(RemovalEntry.Value, /*bUpdateNavigation=*/false);
			ISMComp->MarkRenderStateDirty();
		}
	}
}

void UChaosDistanceFieldProxyComponent::NotifyChunkDetached(const int32 TransformIndex)
{
	const int32 SingleIndex = TransformIndex;
	NotifyChunksDetached(MakeArrayView(&SingleIndex, 1));
}

bool UChaosDistanceFieldProxyComponent::UpdateDetachedChunkTransform(
	const int32 TransformIndex,
	const FTransform& ComponentRelativeTransform)
{
	FChunkProxyBinding* Binding = ChunkBindings.Find(TransformIndex);
	if (Binding == nullptr || !Binding->bActive)
	{
		return false;
	}

	UInstancedStaticMeshComponent* ISMComp = Binding->ISMComponent.Get();
	if (!IsValid(ISMComp) || !ISMComp->IsValidId(Binding->InstanceId))
	{
		return false;
	}

	const FTransform UpdatedLocalTM = Binding->InitialLocalTransform * ComponentRelativeTransform;
	ISMComp->UpdateInstanceTransformById(Binding->InstanceId, UpdatedLocalTM, /*bWorldSpace=*/false, /*bTeleport=*/true);
	return true;
}

void UChaosDistanceFieldProxyComponent::ClearProxies()
{
	for (UInstancedStaticMeshComponent* ISMComp : ProxyISMComponents)
	{
		if (IsValid(ISMComp))
		{
			ISMComp->ClearInstances();
			ISMComp->DestroyComponent();
		}
	}

	ProxyISMComponents.Reset();
	ChunkBindings.Reset();
	ActiveProxyInstanceCount = 0;
}

bool UChaosDistanceFieldProxyComponent::IsChunkProxyActive(const int32 TransformIndex) const
{
	const FChunkProxyBinding* Binding = ChunkBindings.Find(TransformIndex);
	return (Binding != nullptr) && Binding->bActive;
}

UInstancedStaticMeshComponent* UChaosDistanceFieldProxyComponent::GetPrimaryProxyISMComponent() const
{
	for (UInstancedStaticMeshComponent* ISMComp : ProxyISMComponents)
	{
		if (IsValid(ISMComp))
		{
			return ISMComp;
		}
	}
	return nullptr;
}
