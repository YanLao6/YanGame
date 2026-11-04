#include "Actor/PushGojoRed.h"

#include "Components/SphereComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PushGojoRed)

namespace
{
	struct FRedGravityLease
	{
		int32   ActiveHits      = 0;
		bool    bHadOverride    = false;
		FVector OverrideGravity = FVector::ZeroVector;
	};

	TMap<TWeakObjectPtr<UMoverComponent>, FRedGravityLease> RedGravityLeases;

	bool AcquireRedGravityLease(UMoverComponent* Mover)
	{
		const TWeakObjectPtr<UMoverComponent> Key(Mover);
		if (FRedGravityLease* Existing = RedGravityLeases.Find(Key))
		{
			++Existing->ActiveHits;
			return true;
		}

		// Mover 未公开覆盖状态；读取反射属性以保留 PhysicsVolume 重力来源。
		const FBoolProperty* OverrideProperty = FindFProperty<FBoolProperty>(UMoverComponent::StaticClass(), TEXT("bHasGravityOverride"));
		if (!OverrideProperty)
		{
			return false;
		}

		FRedGravityLease Lease;
		Lease.ActiveHits   = 1;
		Lease.bHadOverride = OverrideProperty->GetPropertyValue_InContainer(Mover);
		if (Lease.bHadOverride)
		{
			Lease.OverrideGravity = Mover->GetGravityAcceleration();
		}
		RedGravityLeases.Add(Key, Lease);
		Mover->SetGravityOverride(true, FVector::ZeroVector);
		return true;
	}

	void ReleaseRedGravityLease(TWeakObjectPtr<UMoverComponent> Key)
	{
		FRedGravityLease* Lease = RedGravityLeases.Find(Key);
		if (!Lease || --Lease->ActiveHits > 0)
		{
			return;
		}
		if (UMoverComponent* Mover = Key.Get())
		{
			Mover->SetGravityOverride(Lease->bHadOverride, Lease->OverrideGravity);
		}
		RedGravityLeases.Remove(Key);
	}
}

APushGojoRed::APushGojoRed()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates                   = true;
	SetReplicateMovement(true);

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	Collision->InitSphereRadius(24.0f);
	Collision->SetCollisionProfileName(TEXT("BlockAllDynamic"));
	Collision->OnComponentHit.AddDynamic(this, &APushGojoRed::HandleHit);
	SetRootComponent(Collision);

	ProjectileMovement                           = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("ProjectileMovement"));
	ProjectileMovement->UpdatedComponent         = Collision;
	ProjectileMovement->ProjectileGravityScale   = 0.0f;
	ProjectileMovement->bRotationFollowsVelocity = true;
	ProjectileMovement->InitialSpeed             = 0.0f;
	ProjectileMovement->bShouldBounce            = false;
}

void APushGojoRed::Launch(const FVector& Location, const FVector& Direction)
{
	if (!HasAuthority() || Direction.IsNearlyZero())
	{
		return;
	}
	SetActorLocation(Location);
	Collision->IgnoreActorWhenMoving(GetOwner(), true);
	ProjectileMovement->Velocity = Direction.GetSafeNormal() * FlightSpeed;
	ProjectileMovement->MaxSpeed = FlightSpeed;
	ProjectileMovement->UpdateComponentVelocity();
	SetLifeSpan(6.0f);
}

void APushGojoRed::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(APushGojoRed, AffectedPawn);
}

void APushGojoRed::HandleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit)
{
	if (!HasAuthority() || AffectedMover.IsValid())
	{
		return;
	}
	APawn* Target = Cast<APawn>(OtherActor);
	if (!Target || Target == GetInstigator())
	{
		return;
	}
	UMoverComponent* Mover = Target->FindComponentByClass<UMoverComponent>();
	if (!Mover || !Target->FindComponentByClass<UNetworkPhysicsComponent>())
	{
		Destroy();
		return;
	}
	const FVector Direction = ProjectileMovement->Velocity.GetSafeNormal();
	if (Direction.IsNearlyZero() || !UMoverAuthorityLibrary::ApplyChaosVelocity(Mover, Direction * PushSpeed, true, true))
	{
		Destroy();
		return;
	}
	if (!AcquireRedGravityLease(Mover))
	{
		Destroy();
		return;
	}
	AffectedMover    = Mover;
	bHasGravityLease = true;
	AffectedPawn     = Target;
	bAlwaysRelevant  = true;
	ForceNetUpdate();
	UMoverAuthorityLibrary::ApplyNoLanding(Mover, NoGravityDuration);
	ProjectileMovement->StopMovementImmediately();
	ProjectileMovement->Deactivate();
	Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AttachToActor(Target, FAttachmentTransformRules::KeepWorldTransform);
	SetLifeSpan(FMath::Max(NoGravityDuration, 0.01f));
}

void APushGojoRed::OnRep_AffectedPawn()
{
	if (HasAuthority() || bHasGravityLease || !AffectedPawn)
	{
		return;
	}
	if (UMoverComponent* Mover = AffectedPawn->FindComponentByClass<UMoverComponent>())
	{
		if (AcquireRedGravityLease(Mover))
		{
			AffectedMover    = Mover;
			bHasGravityLease = true;
		}
	}
}

void APushGojoRed::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bHasGravityLease)
	{
		ReleaseRedGravityLease(AffectedMover);
		bHasGravityLease = false;
	}
	Super::EndPlay(EndPlayReason);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedGravityLeaseTest, "YanGame.ShinjukuShowdown.Red.GravityLease", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedGravityLeaseTest::RunTest(const FString& Parameters)
{
	UMoverComponent*     Mover            = NewObject<UMoverComponent>(GetTransientPackage());
	const FBoolProperty* OverrideProperty = FindFProperty<FBoolProperty>(UMoverComponent::StaticClass(), TEXT("bHasGravityOverride"));
	if (!TestNotNull(TEXT("Mover 重力覆盖属性"), OverrideProperty))
	{
		return false;
	}

	TestFalse(TEXT("初始使用环境重力"), OverrideProperty->GetPropertyValue_InContainer(Mover));
	TestTrue(TEXT("第一次获取"), AcquireRedGravityLease(Mover));
	TestTrue(TEXT("第二次获取"), AcquireRedGravityLease(Mover));
	TestEqual(TEXT("命中期间为零重力"), Mover->GetGravityAcceleration(), FVector::ZeroVector);
	ReleaseRedGravityLease(Mover);
	TestEqual(TEXT("较早命中结束仍为零重力"), Mover->GetGravityAcceleration(), FVector::ZeroVector);
	ReleaseRedGravityLease(Mover);
	TestFalse(TEXT("最后一次命中结束恢复环境重力来源"), OverrideProperty->GetPropertyValue_InContainer(Mover));

	const FVector CustomGravity(0.0f, 0.0f, -350.0f);
	Mover->SetGravityOverride(true, CustomGravity);
	TestTrue(TEXT("自定义重力获取"), AcquireRedGravityLease(Mover));
	ReleaseRedGravityLease(Mover);
	TestTrue(TEXT("自定义重力覆盖状态保留"), OverrideProperty->GetPropertyValue_InContainer(Mover));
	TestEqual(TEXT("自定义重力数值保留"), Mover->GetGravityAcceleration(), CustomGravity);
	return true;
}
#endif
