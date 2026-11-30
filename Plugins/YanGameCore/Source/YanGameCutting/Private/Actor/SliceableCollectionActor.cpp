#include "Actor/SliceableCollectionActor.h"

#include "Chaos/ChaosNotifyHandlerInterface.h"
#include "DrawDebugHelpers.h"
#include "Field/FieldSystemObjects.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "GeometryCollection/GeometryCollectionSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SliceableCollectionActor)

DEFINE_LOG_CATEGORY_STATIC(LogSliceableCollection, Log, All);

ASliceableCollectionActor::ASliceableCollectionActor()
{
	GetGeometryCollectionComponent()->bNotifyCollisions = true;
}

void ASliceableCollectionActor::BeginPlay()
{
	UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
	const UGeometryCollection* RestCollection = Collection->GetRestCollection();
	if (!RestCollection)
	{
		UE_LOG(LogSliceableCollection, Warning, TEXT("%s：未设置 RestCollection。"), *GetName());
	}
	else if (Collection->GetCurrentTransforms().Num() <= 1)
	{
		UE_LOG(LogSliceableCollection, Warning, TEXT("%s：RestCollection [%s] 没有可斩开的预破碎结构。"), *GetName(), *RestCollection->GetName());
	}

	if (Collection->ObjectType != EObjectStateTypeEnum::Chaos_Object_Dynamic && ReleaseRadius <= 0.0f)
	{
		UE_LOG(LogSliceableCollection, Warning, TEXT("%s：非动态破碎体需要正的 ReleaseRadius 才能让断开的碎块掉落。"), *GetName());
	}
	if (!Collection->bNotifyCollisions)
	{
		UE_LOG(LogSliceableCollection, Warning, TEXT("%s：Notify Collisions 未启用，请启用碰撞通知或直接调用 SliceByAngle。"), *GetName());
	}

	FGeometryCollectionDamagePropagationData PropagationData;
	PropagationData.bEnabled = BreakDamagePropagationFactor > 0.0f;
	PropagationData.BreakDamagePropagationFactor = BreakDamagePropagationFactor;
	PropagationData.ShockDamagePropagationFactor = 0.0f;
	Collection->DamagePropagationData = PropagationData;
	Collection->bEnableDamageFromCollision = !bDisableCollisionDamage;
	Collection->ResetState();
	Collection->OnChaosPhysicsCollision.AddUniqueDynamic(this, &ASliceableCollectionActor::HandlePhysicsCollision);

	Super::BeginPlay();
}

void ASliceableCollectionActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetGeometryCollectionComponent()->OnChaosPhysicsCollision.RemoveDynamic(this, &ASliceableCollectionActor::HandlePhysicsCollision);
	Super::EndPlay(EndPlayReason);
}

void ASliceableCollectionActor::SliceByAngle(FVector WorldImpactPoint, FVector ImpactDirection, float AngleDegrees)
{
	SliceByPlane(WorldImpactPoint, ComputeSliceNormal(ImpactDirection, AngleDegrees));
}

void ASliceableCollectionActor::SliceByPlane(FVector WorldOrigin, FVector WorldNormal)
{
	if (MaxSliceCount > 0 && SliceCount >= MaxSliceCount)
	{
		return;
	}

	const FVector PlaneNormal = WorldNormal.GetSafeNormal();
	if (PlaneNormal.IsNearlyZero())
	{
		UE_LOG(LogSliceableCollection, Warning, TEXT("%s：切面法线为零，忽略本次斩击。"), *GetName());
		return;
	}

	UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
	if (ReleaseRadius > 0.0f)
	{
		Collection->ApplyKinematicField(ReleaseRadius, WorldOrigin);
	}

	// PlaneFalloff 只覆盖法线负侧；偏移场中心使切割带以原切面对称。
	UPlaneFalloff* SliceField = NewObject<UPlaneFalloff>(this);
	SliceField->SetPlaneFalloff(SliceStrain, 0.0f, 1.0f, 0.0f, SliceHalfThickness * 2.0f,
		WorldOrigin + PlaneNormal * SliceHalfThickness, PlaneNormal, EFieldFalloffType::Field_FallOff_None);
	Collection->ApplyPhysicsField(true, EGeometryCollectionPhysicsTypeEnum::Chaos_ExternalClusterStrain, nullptr, SliceField);

	if (bDrawDebugSlice)
	{
		ReportSliceCoverage(*Collection, WorldOrigin, PlaneNormal);
		if (const UWorld* World = GetWorld())
		{
			DrawDebugBox(World, WorldOrigin, FVector(SliceHalfThickness, DebugSliceExtent, DebugSliceExtent),
				PlaneNormal.ToOrientationQuat(), FColor::Red, false, 5.0f, 0, 1.0f);
		}
	}

	++SliceCount;
	OnSliced(WorldOrigin, PlaneNormal);
}

void ASliceableCollectionActor::OnSliced_Implementation(FVector SliceOrigin, FVector SliceNormal)
{
}

void ASliceableCollectionActor::HandlePhysicsCollision(const FChaosPhysicsCollisionInfo& CollisionInfo)
{
	if (CollisionInfo.AccumulatedImpulse.Size() < ImpactImpulseThreshold)
	{
		return;
	}

	const FVector ImpactDirection = CollisionInfo.OtherVelocity.IsNearlyZero() ? -CollisionInfo.Normal : CollisionInfo.OtherVelocity;
	SliceByAngle(CollisionInfo.Location, ImpactDirection, SliceAngleDegrees);
}

FVector ASliceableCollectionActor::ComputeSliceNormal(FVector ImpactDirection, float AngleDegrees)
{
	const FVector Forward = ImpactDirection.GetSafeNormal();
	FVector Right = FVector::CrossProduct(Forward, FVector::UpVector);
	if (Right.IsNearlyZero())
	{
		Right = FVector::CrossProduct(Forward, FVector::ForwardVector);
	}
	Right = Right.GetSafeNormal();

	const FVector Up = FVector::CrossProduct(Right, Forward);
	const float Radians = FMath::DegreesToRadians(AngleDegrees);
	const FVector Blade = Right * FMath::Cos(Radians) + Up * FMath::Sin(Radians);
	return FVector::CrossProduct(Blade, Forward).GetSafeNormal();
}

void ASliceableCollectionActor::ReportSliceCoverage(UGeometryCollectionComponent& Collection, FVector WorldOrigin, FVector PlaneNormal) const
{
	const UWorld* World = GetWorld();
	const FTransform ComponentToWorld = Collection.GetComponentTransform();
	const TArray<FTransform> BoneTransforms = Collection.GetCurrentTransforms();
	int32 CoveredCount = 0;
	for (const FTransform& BoneTransform : BoneTransforms)
	{
		const FVector BoneLocation = ComponentToWorld.TransformPosition(BoneTransform.GetLocation());
		if (FMath::Abs(FVector::DotProduct(BoneLocation - WorldOrigin, PlaneNormal)) <= SliceHalfThickness)
		{
			++CoveredCount;
			if (World)
			{
				DrawDebugPoint(World, BoneLocation, 8.0f, FColor::Yellow, false, 5.0f);
			}
		}
	}

	FString ThresholdText;
	for (const float Threshold : Collection.DamageThreshold)
	{
		ThresholdText += FString::Printf(TEXT(" %g"), Threshold);
	}
	UE_LOG(LogSliceableCollection, Log, TEXT("%s：RestCollection [%s]，切割带覆盖 %d/%d，SliceStrain %g，DamageThreshold:%s。"),
		*GetName(), *GetNameSafe(Collection.GetRestCollection()), CoveredCount, BoneTransforms.Num(), SliceStrain, *ThresholdText);
	if (Collection.bUseSizeSpecificDamageThreshold)
	{
		UE_LOG(LogSliceableCollection, Log, TEXT("%s：已启用 Size Specific Damage Threshold，阈值按碎块尺寸计算。"), *GetName());
	}
}
