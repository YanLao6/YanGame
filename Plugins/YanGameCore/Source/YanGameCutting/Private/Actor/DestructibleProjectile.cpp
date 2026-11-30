#include "Actor/DestructibleProjectile.h"

#include "Chaos/ChaosNotifyHandlerInterface.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DestructibleProjectile)

DEFINE_LOG_CATEGORY_STATIC(LogDestructibleProjectile, Log, All);

ADestructibleProjectile::ADestructibleProjectile()
{
	UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
	Collection->ObjectType = EObjectStateTypeEnum::Chaos_Object_Kinematic;
	Collection->bNotifyCollisions = true;
}

void ADestructibleProjectile::BeginPlay()
{
	UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
	if (!Collection->bNotifyCollisions)
	{
		UE_LOG(LogDestructibleProjectile, Warning, TEXT("%s：Notify Collisions 未启用，无法收到 Chaos 撞击事件。"), *GetName());
	}
	Collection->OnChaosPhysicsCollision.AddUniqueDynamic(this, &ADestructibleProjectile::HandlePhysicsCollision);

	Super::BeginPlay();
}

void ADestructibleProjectile::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetGeometryCollectionComponent()->OnChaosPhysicsCollision.RemoveDynamic(this, &ADestructibleProjectile::HandlePhysicsCollision);
	Super::EndPlay(EndPlayReason);
}

void ADestructibleProjectile::Launch(FVector Direction, float Speed)
{
	if (bLaunched)
	{
		return;
	}

	const FVector LaunchDirection = Direction.GetSafeNormal();
	if (LaunchDirection.IsNearlyZero())
	{
		UE_LOG(LogDestructibleProjectile, Warning, TEXT("%s：发射方向为零，忽略 Launch。"), *GetName());
		return;
	}

	bLaunched = true;
	UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
	Collection->ObjectType = EObjectStateTypeEnum::Chaos_Object_Dynamic;
	Collection->InitialVelocityType = EInitialVelocityTypeEnum::Chaos_Initial_Velocity_User_Defined;
	Collection->InitialLinearVelocity = LaunchDirection * Speed;
	if (SpinDegreesPerSecond != 0.0f)
	{
		Collection->InitialAngularVelocity = LaunchDirection * FMath::DegreesToRadians(SpinDegreesPerSecond);
	}

	// Geometry Collection 创建 PhysicsProxy 时从 BodyInstance 读取 CCD 配置。
	Collection->BodyInstance.bUseCCD = true;
	Collection->SetEnableGravity(bUseGravity);
	Collection->ResetState();

	if (LifeSpanAfterLaunch > 0.0f)
	{
		SetLifeSpan(LifeSpanAfterLaunch);
	}
}

void ADestructibleProjectile::OnProjectileImpact_Implementation(UPrimitiveComponent* HitComponent, FVector ImpactLocation, FVector ImpactNormal)
{
}

void ADestructibleProjectile::HandlePhysicsCollision(const FChaosPhysicsCollisionInfo& CollisionInfo)
{
	if (!bLaunched || bImpacted || CollisionInfo.AccumulatedImpulse.Size() < ImpactImpulseThreshold)
	{
		return;
	}

	bImpacted = true;
	if (bShatterOnImpact)
	{
		UGeometryCollectionComponent* Collection = GetGeometryCollectionComponent();
		Collection->ApplyExternalStrain(Collection->GetRootIndex(), CollisionInfo.Location,
			ImpactStrainRadius, 1, 1.0f, ImpactStrain);
	}

	OnProjectileImpact(CollisionInfo.OtherComponent.Get(), CollisionInfo.Location, CollisionInfo.Normal);
}
